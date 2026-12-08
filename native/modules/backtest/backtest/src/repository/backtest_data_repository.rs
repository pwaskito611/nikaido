//! Bulk market-data loading for the database backtest.
//! Loads data in ordered phases: METADATA -> CANDLES -> RELATED PAIRS
//! -> FUNDAMENTALS -> NEWS -> CASH FLOWS.
//!
//! Uses `sqlx::AnyPool` so the same code serves MySQL (production) and SQLite
//! (repository tests). All bulk reads finish before this function returns.

use chrono::{Datelike, NaiveDate, NaiveDateTime, TimeZone, Utc};
use sqlx::{AnyPool, Row};

use crate::repo::error::RepositoryError;
use crate::repo::market_data_snapshot::{
    Candle, CashFlow, CashFlowEventType, CashFlowStatus, FundamentalObservationData,
    MarketDataSnapshot, Money, NewsItemData, Price, Quantity, RelatedPairMarketData,
    StrategyCashFlowData, VolumeType,
};
use crate::repo::numeric::{optional_to_fixed, required_positive_f64, to_fixed};

// === Row structs (private to this module; only this file sees them) ===

struct MarketPairRow {
    base: String,
    quote: String,
    contract_size: Option<f64>,
    quantity_unit: Option<String>,
    tick_size: Option<f64>,
    tick_value: Option<f64>,
    minimum_quantity: Option<f64>,
    quantity_step: Option<f64>,
    initial_margin_rate: Option<f64>,
}

struct MarketPriceRow {
    id: i64,
    price_date: String,
    open: Option<f64>,
    close: Option<f64>,
    high: Option<f64>,
    low: Option<f64>,
    bid_open: Option<f64>,
    bid_high: Option<f64>,
    bid_low: Option<f64>,
    bid_close: Option<f64>,
    ask_open: Option<f64>,
    ask_high: Option<f64>,
    ask_low: Option<f64>,
    ask_close: Option<f64>,
    volume: Option<f64>,
    volume_type: Option<String>,
}

struct TimeframeRow {
    name: String,
}

struct RelatedPairLinkRow {
    related_market_pair_id: i64,
    timeframe_type_id: Option<i64>,
}

struct RelatedMarketPairRow {
    id: i64,
    base: String,
    quote: String,
}

struct CashFlowRow {
    id: i64,
    market_pair_id: i64,
    event_type: String,
    amount_per_unit: f64,
    announced_at: Option<String>,
    available_at: String,
    ex_date: Option<String>,
    record_date: Option<String>,
    payable_at: Option<String>,
    status: String,
    source: Option<String>,
}

struct FundamentalObservationRow {
    id: i64,
    fundamental_id: i64,
    market_pair_id: i64,
    fundamental_name: String,
    category: Option<String>,
    code: String,
    name: String,
    value_json: String,
    datetime: String,
    released_at: String,
}

struct NewsItemRow {
    id: i64,
    market_pair_id: i64,
    source: String,
    title: String,
    content: String,
    published_at: String,
    available_at: String,
    relevance_score: f64,
    impact_score: f64,
    impact_lag_seconds: i64,
    impact_duration_seconds: i64,
    confidence_score: f64,
    assessment_method: String,
}

// === Public entry ===

pub struct BacktestDataRepository {
    pool: AnyPool,
}

pub struct BacktestDataQuery<'a> {
    pub market_pair_id: u64,
    pub timeframe_type_id: u64,
    pub from: &'a str,
    pub to: &'a str,
    pub include_cash_flows: bool,
    pub use_related_pairs: bool,
    pub use_fundamentals: bool,
    pub warmup_lookback: usize,
}

impl BacktestDataRepository {
    pub fn new(pool: AnyPool) -> Self {
        Self { pool }
    }

    /// Load one market-data snapshot for a backtest.
    ///
    /// All bulk reads finish before this returns; nothing is deferred into
    /// the execution loop. Financial values are returned as fixed-point
    /// `i64` at `SCALE = 1e8`.
    pub async fn load(
        &self,
        query: BacktestDataQuery<'_>,
    ) -> Result<MarketDataSnapshot, RepositoryError> {
        let BacktestDataQuery {
            market_pair_id,
            timeframe_type_id,
            from,
            to,
            include_cash_flows,
            use_related_pairs,
            use_fundamentals,
            warmup_lookback,
        } = query;

        // ── Phase 1: VALIDATE ──
        // Validate query parameters only; domain values are validated by the
        // Action. `from > to` is a string comparison because the schema stores
        // timestamps as lexicographically sortable text.
        if market_pair_id == 0
            || timeframe_type_id == 0
            || from.is_empty()
            || to.is_empty()
            || from > to
        {
            return Err(RepositoryError::InvalidQueryParameters(
                "backtest market-data query parameters",
            ));
        }
        let market_pair_id_i64 = i64::try_from(market_pair_id)
            .map_err(|_| RepositoryError::InvalidQueryParameters("market_pair_id"))?;
        let timeframe_type_id_i64 = i64::try_from(timeframe_type_id)
            .map_err(|_| RepositoryError::InvalidQueryParameters("timeframe_type_id"))?;

        let mut snapshot = MarketDataSnapshot {
            market_pair_id,
            base: String::new(),
            quote: String::new(),
            timeframe_name: String::new(),
            quantity_unit: String::new(),
            contract_size: 0,
            tick_size: Price(0),
            tick_value: Money(0),
            minimum_quantity: Quantity(0),
            quantity_step: Quantity(0),
            initial_margin_rate: 0,
            candles: Vec::new(),
            cash_flows: Vec::new(),
            strategy_cash_flows: Vec::new(),
            related_pairs: Vec::new(),
            fundamental_observations: Vec::new(),
            news_items: Vec::new(),
        };

        // ── Phase 2: METADATA ──
        self.load_contract_metadata(market_pair_id_i64, timeframe_type_id_i64, &mut snapshot)
            .await?;

        // ── Phase 3: CANDLES ──
        self.load_primary_candles(
            market_pair_id_i64,
            timeframe_type_id_i64,
            from,
            to,
            warmup_lookback,
            &mut snapshot,
        )
        .await?;

        // ── Phase 4: RELATED PAIRS ──
        let context_pair_ids = if use_related_pairs {
            self.load_related_pairs(
                market_pair_id_i64,
                timeframe_type_id_i64,
                from,
                to,
                warmup_lookback,
                &mut snapshot,
            )
            .await?
        } else {
            vec![market_pair_id_i64]
        };

        // ── Phase 5: FUNDAMENTALS ──
        if use_fundamentals {
            self.load_fundamentals(&context_pair_ids, from, to, &mut snapshot)
                .await?;
        }

        // ── Phase 6: NEWS ──
        self.load_news(&context_pair_ids, from, to, &mut snapshot)
            .await?;

        // ── Phase 7: CASH FLOWS ──
        self.load_cash_flows(
            &context_pair_ids,
            market_pair_id_i64,
            from,
            to,
            include_cash_flows,
            &mut snapshot,
        )
        .await?;

        // ── Phase 8: OUTPUT ──
        Ok(snapshot)
    }

    // === METADATA ===

    async fn load_contract_metadata(
        &self,
        market_pair_id: i64,
        timeframe_type_id: i64,
        snapshot: &mut MarketDataSnapshot,
    ) -> Result<(), RepositoryError> {
        // Step: fetch the market-pair row.
        let pair_row = sqlx::query(
            "SELECT base, quote, CAST(contract_size AS DOUBLE) AS contract_size, \
                    quantity_unit, CAST(tick_size AS DOUBLE) AS tick_size, \
                    CAST(tick_value AS DOUBLE) AS tick_value, \
                    CAST(minimum_quantity AS DOUBLE) AS minimum_quantity, \
                    CAST(quantity_step AS DOUBLE) AS quantity_step, \
                    CAST(initial_margin_rate AS DOUBLE) AS initial_margin_rate \
             FROM market_pair WHERE id = ? LIMIT 1",
        )
        .bind(market_pair_id)
        .fetch_optional(&self.pool)
        .await?;
        let pair = pair_row.ok_or(RepositoryError::RecordNotFound("market pair"))?;
        let pair = MarketPairRow {
            base: pair.try_get("base")?,
            quote: pair.try_get("quote")?,
            contract_size: pair.try_get("contract_size")?,
            quantity_unit: pair.try_get("quantity_unit")?,
            tick_size: pair.try_get("tick_size")?,
            tick_value: pair.try_get("tick_value")?,
            minimum_quantity: pair.try_get("minimum_quantity")?,
            quantity_step: pair.try_get("quantity_step")?,
            initial_margin_rate: pair.try_get("initial_margin_rate")?,
        };

        // Step: fetch the timeframe row.
        let timeframe_row = sqlx::query("SELECT name FROM timeframe_type WHERE id = ? LIMIT 1")
            .bind(timeframe_type_id)
            .fetch_optional(&self.pool)
            .await?;
        let timeframe = timeframe_row.ok_or(RepositoryError::RecordNotFound("timeframe"))?;
        let timeframe = TimeframeRow {
            name: timeframe.try_get("name")?,
        };

        // Step: copy base, quote, timeframe name into the snapshot.
        snapshot.base = pair.base;
        snapshot.quote = pair.quote;
        snapshot.timeframe_name = timeframe.name;

        // Step: quantity unit defaults to "units"; unsupported values are a
        // contract error, not a silent fallback.
        snapshot.quantity_unit = pair.quantity_unit.unwrap_or_else(|| "units".to_string());
        if snapshot.quantity_unit != "units"
            && snapshot.quantity_unit != "contract"
            && snapshot.quantity_unit != "lot"
        {
            return Err(RepositoryError::InvalidContractSpecification(
                "quantity unit",
            ));
        }

        // Step: validate and convert required contract specifications.
        // `contract_size` and `initial_margin_rate` are ratios (not
        // price/quantity/money), so they stay fixed-point `i64`.
        snapshot.contract_size = to_fixed(
            required_positive_f64(pair.contract_size, "contract size")?,
            "contract size",
        )?;
        snapshot.tick_size = Price(to_fixed(
            required_positive_f64(pair.tick_size, "tick size")?,
            "tick size",
        )?);
        snapshot.tick_value = Money(to_fixed(
            required_positive_f64(pair.tick_value, "tick value")?,
            "tick value",
        )?);
        snapshot.minimum_quantity = Quantity(to_fixed(
            required_positive_f64(pair.minimum_quantity, "minimum quantity")?,
            "minimum quantity",
        )?);
        snapshot.quantity_step = Quantity(to_fixed(
            required_positive_f64(pair.quantity_step, "quantity step")?,
            "quantity step",
        )?);
        snapshot.initial_margin_rate = to_fixed(
            required_positive_f64(pair.initial_margin_rate, "initial margin rate")?,
            "initial margin rate",
        )?;
        Ok(())
    }

    // === CANDLES ===

    async fn load_primary_candles(
        &self,
        market_pair_id: i64,
        timeframe_type_id: i64,
        from: &str,
        to: &str,
        warmup_lookback: usize,
        snapshot: &mut MarketDataSnapshot,
    ) -> Result<(), RepositoryError> {
        // Step: load warm-up + range candles for the primary pair.
        let window = self
            .load_candles(market_pair_id, timeframe_type_id, from, to, warmup_lookback)
            .await?;
        // Step: move candles into the snapshot.
        snapshot.candles = window.candles;
        // Step: require at least one in-range candle.
        if window.in_range_count == 0 {
            return Err(RepositoryError::NoMarketData("candles in selected range"));
        }
        Ok(())
    }

    async fn load_candles(
        &self,
        market_pair_id: i64,
        timeframe_type_id: i64,
        from: &str,
        to: &str,
        warmup_lookback: usize,
    ) -> Result<CandleWindow, RepositoryError> {
        // Step: fetch the configured warm-up candles before `from`, newest first.
        let warmup_rows = sqlx::query(
            "SELECT id, CAST(price_date AS CHAR) AS price_date, \
                    CAST(open AS DOUBLE) AS open, \
                    CAST(close AS DOUBLE) AS close, CAST(high AS DOUBLE) AS high, \
                    CAST(low AS DOUBLE) AS low, \
                    CAST(bid_open AS DOUBLE) AS bid_open, \
                    CAST(bid_high AS DOUBLE) AS bid_high, \
                    CAST(bid_low AS DOUBLE) AS bid_low, \
                    CAST(bid_close AS DOUBLE) AS bid_close, \
                    CAST(ask_open AS DOUBLE) AS ask_open, \
                    CAST(ask_high AS DOUBLE) AS ask_high, \
                    CAST(ask_low AS DOUBLE) AS ask_low, \
                    CAST(ask_close AS DOUBLE) AS ask_close, \
                    CAST(volume AS DOUBLE) AS volume, volume_type \
             FROM market_price \
             WHERE pair_id = ? AND timeframe_type_id = ? AND price_date < ? \
             ORDER BY price_date DESC, id DESC LIMIT ?",
        )
        .bind(market_pair_id)
        .bind(timeframe_type_id)
        .bind(from)
        .bind(
            i64::try_from(warmup_lookback)
                .map_err(|_| RepositoryError::InvalidQueryParameters("warmup_lookback"))?,
        )
        .fetch_all(&self.pool)
        .await?;
        let mut warmup = parse_price_rows(&warmup_rows)?;
        // Step: reverse into chronological ascending order.
        warmup.reverse();

        // Step: fetch candles within `[from, to]`, ascending.
        let ranged_rows = sqlx::query(
            "SELECT id, CAST(price_date AS CHAR) AS price_date, \
                    CAST(open AS DOUBLE) AS open, \
                    CAST(close AS DOUBLE) AS close, CAST(high AS DOUBLE) AS high, \
                    CAST(low AS DOUBLE) AS low, \
                    CAST(bid_open AS DOUBLE) AS bid_open, \
                    CAST(bid_high AS DOUBLE) AS bid_high, \
                    CAST(bid_low AS DOUBLE) AS bid_low, \
                    CAST(bid_close AS DOUBLE) AS bid_close, \
                    CAST(ask_open AS DOUBLE) AS ask_open, \
                    CAST(ask_high AS DOUBLE) AS ask_high, \
                    CAST(ask_low AS DOUBLE) AS ask_low, \
                    CAST(ask_close AS DOUBLE) AS ask_close, \
                    CAST(volume AS DOUBLE) AS volume, volume_type \
             FROM market_price \
             WHERE pair_id = ? AND timeframe_type_id = ? \
               AND price_date >= ? AND price_date <= ? \
             ORDER BY price_date ASC, id ASC",
        )
        .bind(market_pair_id)
        .bind(timeframe_type_id)
        .bind(from)
        .bind(to)
        .fetch_all(&self.pool)
        .await?;
        let ranged = parse_price_rows(&ranged_rows)?;

        // Step: concatenate warm-up then in-range candles.
        let in_range_count = ranged.len();
        let mut candles = Vec::with_capacity(warmup.len() + ranged.len());
        for row in warmup {
            candles.push(candle_from_row(row)?);
        }
        for row in ranged {
            candles.push(candle_from_row(row)?);
        }
        Ok(CandleWindow {
            candles,
            in_range_count,
        })
    }

    // === RELATED PAIRS ===

    async fn load_related_pairs(
        &self,
        market_pair_id: i64,
        timeframe_type_id: i64,
        from: &str,
        to: &str,
        warmup_lookback: usize,
        snapshot: &mut MarketDataSnapshot,
    ) -> Result<Vec<i64>, RepositoryError> {
        // Step: start with the primary pair in the context set.
        let mut context_pair_ids: Vec<i64> = vec![market_pair_id];

        // Step: fetch the related-pair link rows for the primary pair.
        let link_rows = sqlx::query(
            "SELECT related_market_pair_id, timeframe_type_id \
             FROM market_pair_related_pairs \
             WHERE market_pair_id = ? \
             ORDER BY related_market_pair_id ASC",
        )
        .bind(market_pair_id)
        .fetch_all(&self.pool)
        .await?;
        let links: Vec<RelatedPairLinkRow> = link_rows
            .iter()
            .map(|row| {
                Ok(RelatedPairLinkRow {
                    related_market_pair_id: row.try_get("related_market_pair_id")?,
                    timeframe_type_id: row.try_get("timeframe_type_id")?,
                })
            })
            .collect::<Result<_, sqlx::Error>>()?;

        // Step: for each link, load metadata + candles.
        snapshot.related_pairs.reserve(links.len());
        for link in links {
            // Step: fetch related pair metadata.
            let pair_row =
                sqlx::query("SELECT id, base, quote FROM market_pair WHERE id = ? LIMIT 1")
                    .bind(link.related_market_pair_id)
                    .fetch_optional(&self.pool)
                    .await?;
            let Some(pair_row) = pair_row else {
                // Step: skip links whose pair has been removed.
                continue;
            };
            let related = RelatedMarketPairRow {
                id: pair_row.try_get("id")?,
                base: pair_row.try_get("base")?,
                quote: pair_row.try_get("quote")?,
            };

            // Step: fall back to the primary timeframe when the link does not
            // override it.
            let related_timeframe_id = link.timeframe_type_id.unwrap_or(timeframe_type_id);
            let window = self
                .load_candles(
                    link.related_market_pair_id,
                    related_timeframe_id,
                    from,
                    to,
                    warmup_lookback,
                )
                .await?;

            // Step: append the related pair and its candles.
            snapshot.related_pairs.push(RelatedPairMarketData {
                market_pair_id: u64::try_from(related.id)
                    .map_err(|_| RepositoryError::InvalidQueryParameters("related pair id"))?,
                timeframe_type_id: u64::try_from(related_timeframe_id)
                    .map_err(|_| RepositoryError::InvalidQueryParameters("timeframe id"))?,
                base: related.base,
                quote: related.quote,
                candles: window.candles,
            });
            // Step: add to context.
            context_pair_ids.push(link.related_market_pair_id);
        }

        // Step: sort + dedupe context pair IDs deterministically.
        context_pair_ids.sort_unstable();
        context_pair_ids.dedup();
        Ok(context_pair_ids)
    }

    // === FUNDAMENTALS ===

    async fn load_fundamentals(
        &self,
        context_pair_ids: &[i64],
        from: &str,
        to: &str,
        snapshot: &mut MarketDataSnapshot,
    ) -> Result<(), RepositoryError> {
        // Point-in-time query: a fundamental is visible at `max(datetime, released_at)`;
        // when `released_at < from`, only the prior latest value is carried forward.
        const FUNDAMENTAL_QUERY: &str = "\
            SELECT contents.id AS id, contents.fundamental_id AS fundamental_id, \
                   related.pair_id AS market_pair_id, fundamentals.name AS fundamental_name, \
                   fundamentals.category AS category, contents.code AS code, \
                   contents.name AS name, contents.value AS value_json, \
                   CAST(contents.datetime AS CHAR) AS datetime, \
                   CAST(contents.released_at AS CHAR) AS released_at \
            FROM fundamental_related AS related \
            INNER JOIN fundamental_contents AS contents \
              ON contents.fundamental_id = related.fundamental_id \
            INNER JOIN fundamentals ON fundamentals.id = contents.fundamental_id \
            WHERE related.pair_id = ? AND contents.released_at IS NOT NULL \
              AND contents.datetime <= ? AND contents.released_at <= ? \
              AND (contents.released_at >= ? OR (contents.released_at < ? AND \
                   contents.datetime = (SELECT MAX(prior.datetime) \
                       FROM fundamental_contents AS prior \
                       WHERE prior.fundamental_id = contents.fundamental_id \
                         AND prior.code = contents.code \
                         AND prior.released_at IS NOT NULL \
                         AND prior.released_at < ?))) \
            ORDER BY contents.released_at, contents.datetime, contents.id";

        // Step: run the query for each context pair.
        for context_pair_id in context_pair_ids {
            let rows = sqlx::query(FUNDAMENTAL_QUERY)
                .bind(context_pair_id)
                .bind(to)
                .bind(to)
                .bind(from)
                .bind(from)
                .bind(from)
                .fetch_all(&self.pool)
                .await?;

            // Step: convert each row to a typed observation.
            for row in &rows {
                let record = FundamentalObservationRow {
                    id: row.try_get("id")?,
                    fundamental_id: row.try_get("fundamental_id")?,
                    market_pair_id: row.try_get("market_pair_id")?,
                    fundamental_name: row.try_get("fundamental_name")?,
                    category: row.try_get("category")?,
                    code: row.try_get("code")?,
                    name: row.try_get("name")?,
                    value_json: row.try_get("value_json")?,
                    datetime: row.try_get("datetime")?,
                    released_at: row.try_get("released_at")?,
                };
                let datetime = timestamp_micros(&record.datetime, "fundamental datetime")?;
                let released_at = timestamp_micros(&record.released_at, "fundamental released_at")?;
                // Step: visibility is `max(datetime, released_at)`.
                snapshot
                    .fundamental_observations
                    .push(FundamentalObservationData {
                        id: u64::try_from(record.id).map_err(|_| {
                            RepositoryError::InvalidQueryParameters("fundamental id")
                        })?,
                        fundamental_id: u64::try_from(record.fundamental_id).map_err(|_| {
                            RepositoryError::InvalidQueryParameters("fundamental_id")
                        })?,
                        market_pair_id: u64::try_from(record.market_pair_id).map_err(|_| {
                            RepositoryError::InvalidQueryParameters("market_pair_id")
                        })?,
                        fundamental_name: record.fundamental_name,
                        category: record.category.unwrap_or_default(),
                        code: record.code,
                        name: record.name,
                        value_json: record.value_json,
                        datetime_timestamp_micros: datetime,
                        released_at_timestamp_micros: released_at,
                        visible_at_timestamp_micros: datetime.max(released_at),
                    });
            }
        }

        // Keep fundamental observations in a stable, deterministic ordering.
        snapshot.fundamental_observations.sort_by_key(|o| {
            (
                o.visible_at_timestamp_micros,
                o.market_pair_id,
                o.fundamental_id,
                o.code.clone(),
                o.datetime_timestamp_micros,
                o.released_at_timestamp_micros,
            )
        });
        Ok(())
    }

    // === NEWS ===

    async fn load_news(
        &self,
        context_pair_ids: &[i64],
        from: &str,
        to: &str,
        snapshot: &mut MarketDataSnapshot,
    ) -> Result<(), RepositoryError> {
        const NEWS_QUERY: &str = "\
            SELECT items.id AS id, impacts.market_pair_id AS market_pair_id, \
                   items.source AS source, items.title AS title, \
                   items.content AS content, \
                   CAST(items.published_at AS CHAR) AS published_at, \
                   CAST(items.available_at AS CHAR) AS available_at, \
                   CAST(impacts.relevance_score AS DOUBLE) AS relevance_score, \
                   CAST(impacts.impact_score AS DOUBLE) AS impact_score, \
                   impacts.impact_lag_seconds AS impact_lag_seconds, \
                   impacts.impact_duration_seconds AS impact_duration_seconds, \
                   CAST(impacts.confidence_score AS DOUBLE) AS confidence_score, \
                   impacts.assessment_method AS assessment_method \
            FROM news_market_pair_impacts AS impacts \
            INNER JOIN news_items AS items ON items.id = impacts.news_item_id \
            WHERE impacts.market_pair_id = ? AND items.available_at <= ? \
              AND items.published_at >= ? AND items.published_at <= ? \
            ORDER BY items.available_at, items.published_at, items.id";

        // Step: earliest publication bound is two years before `from`.
        let earliest_news_publication = two_years_before(from)?;

        // Step: run the query for each context pair.
        for context_pair_id in context_pair_ids {
            let rows = sqlx::query(NEWS_QUERY)
                .bind(context_pair_id)
                .bind(to)
                .bind(&earliest_news_publication)
                .bind(to)
                .fetch_all(&self.pool)
                .await?;

            for row in &rows {
                let record = NewsItemRow {
                    id: row.try_get("id")?,
                    market_pair_id: row.try_get("market_pair_id")?,
                    source: row.try_get("source")?,
                    title: row.try_get("title")?,
                    content: row.try_get("content")?,
                    published_at: row.try_get("published_at")?,
                    available_at: row.try_get("available_at")?,
                    relevance_score: row.try_get("relevance_score")?,
                    impact_score: row.try_get("impact_score")?,
                    impact_lag_seconds: row.try_get("impact_lag_seconds")?,
                    impact_duration_seconds: row.try_get("impact_duration_seconds")?,
                    confidence_score: row.try_get("confidence_score")?,
                    assessment_method: row.try_get("assessment_method")?,
                };
                // Step: convert timestamps and derive the impact window.
                let published_at = timestamp_micros(&record.published_at, "news published_at")?;
                let available_at = timestamp_micros(&record.available_at, "news available_at")?;
                let impact_starts_at = add_seconds(published_at, record.impact_lag_seconds)?;
                let impact_ends_at = add_seconds(impact_starts_at, record.impact_duration_seconds)?;

                snapshot.news_items.push(NewsItemData {
                    id: u64::try_from(record.id)
                        .map_err(|_| RepositoryError::InvalidQueryParameters("news id"))?,
                    market_pair_id: u64::try_from(record.market_pair_id).map_err(|_| {
                        RepositoryError::InvalidQueryParameters("news market_pair_id")
                    })?,
                    source: record.source,
                    title: record.title,
                    content: record.content,
                    published_at_timestamp_micros: published_at,
                    available_at_timestamp_micros: available_at,
                    impact_starts_at_timestamp_micros: impact_starts_at,
                    impact_ends_at_timestamp_micros: impact_ends_at,
                    relevance_score: record.relevance_score,
                    impact_score: record.impact_score,
                    confidence_score: record.confidence_score,
                    assessment_method: record.assessment_method,
                });
            }
        }

        // Step: stable sort by (available_at, published_at, id).
        snapshot.news_items.sort_by_key(|n| {
            (
                n.available_at_timestamp_micros,
                n.published_at_timestamp_micros,
                n.id,
            )
        });
        Ok(())
    }

    // === CASH FLOWS ===

    async fn load_cash_flows(
        &self,
        context_pair_ids: &[i64],
        market_pair_id: i64,
        from: &str,
        to: &str,
        include_cash_flows: bool,
        snapshot: &mut MarketDataSnapshot,
    ) -> Result<(), RepositoryError> {
        // Step: run the point-in-time cash-flow query for each context pair.
        for context_pair_id in context_pair_ids {
            let rows = sqlx::query(
                "SELECT id, market_pair_id, event_type, \
                        CAST(amount_per_unit AS DOUBLE) AS amount_per_unit, \
                        CAST(announced_at AS CHAR) AS announced_at, \
                        CAST(available_at AS CHAR) AS available_at, \
                        CAST(ex_date AS CHAR) AS ex_date, \
                        CAST(record_date AS CHAR) AS record_date, \
                        CAST(payable_at AS CHAR) AS payable_at, status, source \
                 FROM market_pair_cash_flows \
                 WHERE market_pair_id = ? \
                   AND available_at <= ? \
                   AND status <> 'cancelled' \
                   AND (available_at >= ? \
                        OR (ex_date IS NOT NULL AND ex_date >= ?)) \
                 ORDER BY available_at ASC, ex_date ASC, id ASC",
            )
            .bind(context_pair_id)
            .bind(to)
            .bind(from)
            .bind(from)
            .fetch_all(&self.pool)
            .await?;

            snapshot.strategy_cash_flows.reserve(rows.len());

            for row in &rows {
                let record = CashFlowRow {
                    id: row.try_get("id")?,
                    market_pair_id: row.try_get("market_pair_id")?,
                    event_type: row.try_get("event_type")?,
                    amount_per_unit: row.try_get("amount_per_unit")?,
                    announced_at: row.try_get("announced_at")?,
                    available_at: row.try_get("available_at")?,
                    ex_date: row.try_get("ex_date")?,
                    record_date: row.try_get("record_date")?,
                    payable_at: row.try_get("payable_at")?,
                    status: row.try_get("status")?,
                    source: row.try_get("source")?,
                };

                // Step: convert each optional timestamp separately so
                // `visible_at` is `max(available_at, announced_at)`.
                let announced_at = match &record.announced_at {
                    Some(s) => Some(timestamp_micros(s, "cash flow announced_at")?),
                    None => None,
                };
                let available_at =
                    timestamp_micros(&record.available_at, "cash flow available_at")?;
                let ex_date = match &record.ex_date {
                    Some(s) => Some(timestamp_micros(s, "cash flow ex_date")?),
                    None => None,
                };
                let record_date = match &record.record_date {
                    Some(s) => Some(timestamp_micros(s, "cash flow record_date")?),
                    None => None,
                };
                let payable_at = match &record.payable_at {
                    Some(s) => Some(timestamp_micros(s, "cash flow payable_at")?),
                    None => None,
                };
                let visible_at = available_at.max(announced_at.unwrap_or(available_at));

                // Step: push the strategy-level cash-flow event.
                snapshot.strategy_cash_flows.push(StrategyCashFlowData {
                    id: record.id,
                    market_pair_id: u64::try_from(record.market_pair_id).map_err(|_| {
                        RepositoryError::InvalidQueryParameters("cash flow market_pair_id")
                    })?,
                    event_type: record.event_type.clone(),
                    status: record.status.clone(),
                    announced_at_timestamp_micros: announced_at,
                    ex_date_timestamp_micros: ex_date,
                    record_date_timestamp_micros: record_date,
                    payable_at_timestamp_micros: payable_at,
                    available_at_timestamp_micros: available_at,
                    visible_at_timestamp_micros: visible_at,
                    amount_per_unit: Money(to_fixed(record.amount_per_unit, "cash flow amount")?),
                    source: record.source.clone().unwrap_or_default(),
                });

                // Step: when requested, also push a trading cash flow for the
                // primary pair only, and only when the ex-date falls in range.
                if include_cash_flows
                    && context_pair_id == &market_pair_id
                    && record.event_type == "dividend_adjustment"
                {
                    if let Some(ex_date_str) = &record.ex_date {
                        if ex_date_str.as_str() >= from && ex_date_str.as_str() <= to {
                            snapshot.cash_flows.push(self.to_cash_flow(&record)?);
                        }
                    }
                }
            }
        }

        // Step: stable sort strategy cash flows by (visible_at, pair, id).
        snapshot
            .strategy_cash_flows
            .sort_by_key(|c| (c.visible_at_timestamp_micros, c.market_pair_id, c.id));
        Ok(())
    }

    fn to_cash_flow(&self, record: &CashFlowRow) -> Result<CashFlow, RepositoryError> {
        // Step: a trading cash flow requires an ex-date.
        let ex_date_str =
            record
                .ex_date
                .as_ref()
                .ok_or(RepositoryError::InvalidContractSpecification(
                    "cash flow ex_date",
                ))?;
        // Step: map event_type + status into the closed set.
        let event_type = if record.event_type == "dividend_adjustment" {
            CashFlowEventType::DividendAdjustment
        } else {
            CashFlowEventType::Unknown
        };
        let status = match record.status.as_str() {
            "confirmed" => CashFlowStatus::Confirmed,
            "paid" => CashFlowStatus::Paid,
            _ => CashFlowStatus::Unknown,
        };
        // Step: convert timestamps and amount.
        Ok(CashFlow {
            id: record.id,
            event_type,
            status,
            ex_date_timestamp_micros: timestamp_micros(ex_date_str, "cash flow ex_date")?,
            available_timestamp_micros: timestamp_micros(
                &record.available_at,
                "cash flow available_at",
            )?,
            amount_per_unit: Money(to_fixed(record.amount_per_unit, "cash flow amount")?),
        })
    }
}

// === Row helpers ===

struct CandleWindow {
    candles: Vec<Candle>,
    in_range_count: usize,
}

fn parse_price_rows(rows: &[sqlx::any::AnyRow]) -> Result<Vec<MarketPriceRow>, RepositoryError> {
    rows.iter()
        .map(|row| {
            Ok(MarketPriceRow {
                id: row.try_get("id")?,
                price_date: row.try_get("price_date")?,
                open: row.try_get("open")?,
                close: row.try_get("close")?,
                high: row.try_get("high")?,
                low: row.try_get("low")?,
                bid_open: row.try_get("bid_open")?,
                bid_high: row.try_get("bid_high")?,
                bid_low: row.try_get("bid_low")?,
                bid_close: row.try_get("bid_close")?,
                ask_open: row.try_get("ask_open")?,
                ask_high: row.try_get("ask_high")?,
                ask_low: row.try_get("ask_low")?,
                ask_close: row.try_get("ask_close")?,
                volume: row.try_get("volume")?,
                volume_type: row.try_get("volume_type")?,
            })
        })
        .collect()
}

fn candle_from_row(record: MarketPriceRow) -> Result<Candle, RepositoryError> {
    // Step: convert nullable OHLC prices to fixed-point.
    let open = optional_to_fixed(record.open, "candle open")?.map(Price);
    let high = optional_to_fixed(record.high, "candle high")?.map(Price);
    let low = optional_to_fixed(record.low, "candle low")?.map(Price);
    let close = optional_to_fixed(record.close, "candle close")?.map(Price);
    // Step: convert nullable bid/ask prices to fixed-point.
    let bid_open = optional_to_fixed(record.bid_open, "candle bid_open")?.map(Price);
    let bid_high = optional_to_fixed(record.bid_high, "candle bid_high")?.map(Price);
    let bid_low = optional_to_fixed(record.bid_low, "candle bid_low")?.map(Price);
    let bid_close = optional_to_fixed(record.bid_close, "candle bid_close")?.map(Price);
    let ask_open = optional_to_fixed(record.ask_open, "candle ask_open")?.map(Price);
    let ask_high = optional_to_fixed(record.ask_high, "candle ask_high")?.map(Price);
    let ask_low = optional_to_fixed(record.ask_low, "candle ask_low")?.map(Price);
    let ask_close = optional_to_fixed(record.ask_close, "candle ask_close")?.map(Price);
    // Step: convert nullable volume to fixed-point quantity.
    let volume = optional_to_fixed(record.volume, "candle volume")?.map(Quantity);
    // Step: volume type and timestamps.
    let volume_type = VolumeType::from_db(record.volume_type.as_deref());
    let timestamp_micros = timestamp_micros(&record.price_date, "candle price_date")?;
    Ok(Candle {
        open,
        high,
        low,
        close,
        bid_open,
        bid_high,
        bid_low,
        bid_close,
        ask_open,
        ask_high,
        ask_low,
        ask_close,
        volume,
        volume_type,
        timestamp: record.price_date,
        timestamp_micros,
        id: u64::try_from(record.id)
            .map_err(|_| RepositoryError::InvalidQueryParameters("candle id"))?,
    })
}

// === Timestamp helpers ===

/// Parse a DB timestamp string `YYYY-MM-DD HH:MM:SS[.fraction]` as UTC and
/// return microseconds since the Unix epoch.
fn timestamp_micros(timestamp: &str, field: &'static str) -> Result<i64, RepositoryError> {
    // Step: parse the date/time and optional fractional seconds.
    let naive = NaiveDateTime::parse_from_str(timestamp, "%Y-%m-%d %H:%M:%S%.f")
        .map_err(|_| RepositoryError::InvalidTimestamp(field))?;
    // Step: treat the value as UTC.
    let datetime = Utc.from_utc_datetime(&naive);
    Ok(datetime.timestamp_micros())
}

/// Subtract two calendar years, clamping Feb 29 to Feb 28 in non-leap years.
fn two_years_before(timestamp: &str) -> Result<String, RepositoryError> {
    // Step: parse the input timestamp, including optional fractional seconds.
    let naive = NaiveDateTime::parse_from_str(timestamp, "%Y-%m-%d %H:%M:%S%.f")
        .map_err(|_| RepositoryError::InvalidTimestamp("backtest start"))?;
    let target_year = naive.year() - 2;
    let month = naive.month();
    let day = naive.day();
    // Step: clamp Feb 29 to Feb 28 when the target year is not a leap year.
    let target_day =
        if month == 2 && day == 29 && NaiveDate::from_ymd_opt(target_year, 2, 29).is_none() {
            28
        } else {
            day
        };
    // Step: rebuild the date and format it back to the DB string shape.
    let target_date = NaiveDate::from_ymd_opt(target_year, month, target_day)
        .ok_or(RepositoryError::InvalidTimestamp("backtest start"))?;
    let target = NaiveDateTime::new(target_date, naive.time());
    Ok(target.format("%Y-%m-%d %H:%M:%S%.f").to_string())
}

/// Add `seconds` to a microsecond timestamp with overflow checking.
fn add_seconds(timestamp_micros: i64, seconds: i64) -> Result<i64, RepositoryError> {
    // Step: compute the offset in microseconds with checked arithmetic.
    let offset = seconds
        .checked_mul(1_000_000)
        .ok_or(RepositoryError::NumericOverflow("news impact window"))?;
    // Step: reject out-of-range results instead of wrapping.
    timestamp_micros
        .checked_add(offset)
        .ok_or(RepositoryError::NumericOverflow("news impact window"))
}

// === MySQL connection helper (production only; tests use SQLite via AnyPool) ===

pub struct DatabaseConnection {
    pub host: String,
    pub username: String,
    pub password: String,
    pub database: String,
    pub port: u16,
}

/// Build a MySQL `AnyPool` from the resolved connection settings.
pub async fn connect(connection: &DatabaseConnection) -> Result<AnyPool, RepositoryError> {
    // Step: validate the connection shape before building the URL.
    if connection.host.is_empty() || connection.database.is_empty() || connection.port == 0 {
        return Err(RepositoryError::InvalidQueryParameters(
            "MySQL connection settings",
        ));
    }
    // Step: build a MySQL URL. Credentials are URL-escaped by sqlx's parser
    // when the caller uses structured options; the string form is used here
    // to keep the dependency surface minimal.
    let url = format!(
        "mysql://{}:{}@{}:{}/{}",
        connection.username,
        connection.password,
        connection.host,
        connection.port,
        connection.database
    );
    // Step: open the pool; connection failures are typed DB errors.
    Ok(AnyPool::connect(&url).await?)
}

#[cfg(test)]
#[path = "../../tests/unit/repository/backtest_data_repository_test.rs"]
mod tests;
