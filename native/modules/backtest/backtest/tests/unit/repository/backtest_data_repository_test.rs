#![allow(clippy::expect_used)]

use super::{
    BacktestDataQuery, BacktestDataRepository, MarketPriceRow, add_seconds, candle_from_row,
    timestamp_micros, two_years_before,
};
use crate::repo::error::RepositoryError;
use crate::repo::market_data_snapshot::{Price, Quantity, VolumeType};
use sqlx::any::AnyPoolOptions;
use std::sync::OnceLock;

fn install_any_drivers() {
    static INSTALL: OnceLock<()> = OnceLock::new();
    INSTALL.get_or_init(sqlx::any::install_default_drivers);
}

async fn test_pool() -> Result<sqlx::AnyPool, sqlx::Error> {
    install_any_drivers();
    let pool = AnyPoolOptions::new()
        .max_connections(1)
        .connect("sqlite::memory:")
        .await?;

    for statement in [
        "CREATE TABLE market_pair (
            id INTEGER PRIMARY KEY, base TEXT NOT NULL, quote TEXT NOT NULL,
            contract_size DECIMAL, quantity_unit TEXT, tick_size DECIMAL, tick_value DECIMAL,
            minimum_quantity DECIMAL, quantity_step DECIMAL, initial_margin_rate DECIMAL
        )",
        "CREATE TABLE timeframe_type (id INTEGER PRIMARY KEY, name TEXT NOT NULL)",
        "CREATE TABLE market_price (
            id INTEGER PRIMARY KEY, pair_id INTEGER NOT NULL,
            timeframe_type_id INTEGER NOT NULL, price_date DATETIME NOT NULL,
            open DECIMAL, close DECIMAL, high DECIMAL, low DECIMAL,
            bid_open DECIMAL, bid_high DECIMAL, bid_low DECIMAL, bid_close DECIMAL,
            ask_open DECIMAL, ask_high DECIMAL, ask_low DECIMAL, ask_close DECIMAL,
            volume DECIMAL, volume_type TEXT
        )",
        "CREATE TABLE market_pair_related_pairs (
            market_pair_id INTEGER NOT NULL, related_market_pair_id INTEGER NOT NULL,
            timeframe_type_id INTEGER
        )",
        "CREATE TABLE fundamental_related (pair_id INTEGER, fundamental_id INTEGER)",
        "CREATE TABLE fundamental_contents (
            id INTEGER, fundamental_id INTEGER, code TEXT, name TEXT, value TEXT,
            datetime DATETIME, released_at DATETIME
        )",
        "CREATE TABLE fundamentals (id INTEGER, name TEXT, category TEXT)",
        "CREATE TABLE news_market_pair_impacts (
            news_item_id INTEGER, market_pair_id INTEGER, relevance_score DECIMAL,
            impact_score DECIMAL, impact_lag_seconds INTEGER,
            impact_duration_seconds INTEGER, confidence_score DECIMAL,
            assessment_method TEXT
        )",
        "CREATE TABLE news_items (
            id INTEGER, source TEXT, title TEXT, content TEXT,
            published_at DATETIME, available_at DATETIME
        )",
        "CREATE TABLE market_pair_cash_flows (
            id INTEGER, market_pair_id INTEGER, event_type TEXT,
            amount_per_unit DECIMAL, announced_at DATETIME, available_at DATETIME,
            ex_date DATE, record_date DATE, payable_at DATETIME, status TEXT, source TEXT
        )",
    ] {
        sqlx::query(statement).execute(&pool).await?;
    }

    sqlx::query(
        "INSERT INTO market_pair
         (id, base, quote, contract_size, quantity_unit, tick_size, tick_value,
          minimum_quantity, quantity_step, initial_margin_rate)
         VALUES (1, 'AAA', 'BBB', 10, 'lot', 0.25, 0.5, 0.01, 0.01, 0.1)",
    )
    .execute(&pool)
    .await?;
    sqlx::query("INSERT INTO timeframe_type (id, name) VALUES (2, '1h')")
        .execute(&pool)
        .await?;

    Ok(pool)
}

fn price_row() -> MarketPriceRow {
    MarketPriceRow {
        id: 7,
        price_date: "1970-01-01 00:00:01.250000".to_string(),
        open: Some(1.25),
        close: None,
        high: Some(1.5),
        low: Some(1.0),
        bid_open: None,
        bid_high: None,
        bid_low: None,
        bid_close: None,
        ask_open: None,
        ask_high: None,
        ask_low: None,
        ask_close: None,
        volume: Some(3.5),
        volume_type: Some("traded".to_string()),
    }
}

#[test]
fn candle_conversion_uses_fixed_point_values_and_database_timestamp() {
    let candle = candle_from_row(price_row());

    assert!(matches!(
        candle,
        Ok(value)
            if value.id == 7
                && value.open == Some(Price(125_000_000))
                && value.high == Some(Price(150_000_000))
                && value.volume == Some(Quantity(350_000_000))
                && value.volume_type == VolumeType::Traded
                && value.timestamp_micros == 1_250_000
    ));
}

#[test]
fn rejects_invalid_candle_ids_and_timestamps() {
    let mut row = price_row();
    row.id = -1;
    assert!(matches!(
        candle_from_row(row),
        Err(RepositoryError::InvalidQueryParameters("candle id"))
    ));
    assert!(matches!(
        timestamp_micros("not-a-timestamp", "candle"),
        Err(RepositoryError::InvalidTimestamp("candle"))
    ));
}

#[test]
fn calendar_window_clamps_leap_day_and_checks_timestamp_overflow() {
    assert!(matches!(
        two_years_before("2024-02-29 12:34:56"),
        Ok(value) if value == "2022-02-28 12:34:56"
    ));
    assert!(matches!(
        two_years_before("2026-01-01 12:34:56.000000"),
        Ok(value) if value == "2024-01-01 12:34:56"
    ));
    assert!(matches!(
        two_years_before("2026-03-01 12:34:56.123456"),
        Ok(value) if value == "2024-03-01 12:34:56.123456"
    ));
    assert!(matches!(
        add_seconds(1_000_000, 2),
        Ok(value) if value == 3_000_000
    ));
    assert!(matches!(
        add_seconds(i64::MAX, 1),
        Err(RepositoryError::NumericOverflow("news impact window"))
    ));
}

#[test]
fn loads_contract_metadata_and_ordered_candles_into_one_snapshot() {
    let runtime = tokio::runtime::Runtime::new().expect("test runtime creation succeeds");
    let result = runtime.block_on(async {
        let pool = test_pool().await?;
        sqlx::query(
            "INSERT INTO market_price
             (id, pair_id, timeframe_type_id, price_date, open, close, high, low,
              volume, volume_type)
             VALUES
             (10, 1, 2, '2026-01-01 23:00:00', 1, 1.5, 1.75, 0.75, 8, 'traded'),
             (11, 1, 2, '2026-01-02 00:00:00', 1.5, 2, 2.25, 1.25, 9, 'traded')",
        )
        .execute(&pool)
        .await?;

        let repository = BacktestDataRepository::new(pool);
        let snapshot = repository
            .load(BacktestDataQuery {
                market_pair_id: 1,
                timeframe_type_id: 2,
                from: "2026-01-02 00:00:00",
                to: "2026-01-02 01:00:00",
                include_cash_flows: false,
                use_related_pairs: true,
                use_fundamentals: true,
                warmup_lookback: 200,
            })
            .await?;
        let without_warmup = repository
            .load(BacktestDataQuery {
                market_pair_id: 1,
                timeframe_type_id: 2,
                from: "2026-01-02 00:00:00",
                to: "2026-01-02 01:00:00",
                include_cash_flows: false,
                use_related_pairs: true,
                use_fundamentals: true,
                warmup_lookback: 0,
            })
            .await?;
        Ok::<_, RepositoryError>((snapshot, without_warmup))
    });

    assert!(matches!(
        result,
        Ok((snapshot, without_warmup))
            if snapshot.base == "AAA"
                && snapshot.quote == "BBB"
                && snapshot.timeframe_name == "1h"
                && snapshot.contract_size == 1_000_000_000
                && snapshot.tick_size == Price(25_000_000)
                && snapshot.candles.len() == 2
                && snapshot.candles.first().is_some_and(|candle| candle.id == 10)
                && snapshot.candles.get(1).is_some_and(|candle| candle.id == 11)
                && snapshot.candles.get(1).is_some_and(|candle| candle.close == Some(Price(200_000_000)))
                && without_warmup.candles.len() == 1
                && without_warmup.candles.first().is_some_and(|candle| candle.id == 11)
    ));
}

#[test]
fn skips_related_pair_and_fundamental_queries_when_context_is_disabled() {
    let runtime = tokio::runtime::Runtime::new().expect("test runtime creation succeeds");
    let result = runtime.block_on(async {
        let pool = test_pool().await?;
        sqlx::query(
            "INSERT INTO market_price
             (id, pair_id, timeframe_type_id, price_date, open, close, high, low)
             VALUES (10, 1, 2, '2026-01-02 00:00:00', 1, 1.5, 1.75, 0.75)",
        )
        .execute(&pool)
        .await?;
        sqlx::query("DROP TABLE market_pair_related_pairs")
            .execute(&pool)
            .await?;
        sqlx::query("DROP TABLE fundamental_related")
            .execute(&pool)
            .await?;
        sqlx::query("DROP TABLE fundamental_contents")
            .execute(&pool)
            .await?;
        sqlx::query("DROP TABLE fundamentals")
            .execute(&pool)
            .await?;

        BacktestDataRepository::new(pool)
            .load(BacktestDataQuery {
                market_pair_id: 1,
                timeframe_type_id: 2,
                from: "2026-01-02 00:00:00",
                to: "2026-01-02 01:00:00",
                include_cash_flows: false,
                use_related_pairs: false,
                use_fundamentals: false,
                warmup_lookback: 0,
            })
            .await
    });

    assert!(matches!(
        result,
        Ok(snapshot)
            if snapshot.related_pairs.is_empty()
                && snapshot.fundamental_observations.is_empty()
                && snapshot.candles.len() == 1
    ));
}

#[test]
fn reports_missing_market_data_when_the_requested_range_has_no_candles() {
    let runtime = tokio::runtime::Runtime::new().expect("test runtime creation succeeds");
    let result = runtime.block_on(async {
        let pool = test_pool().await?;
        BacktestDataRepository::new(pool)
            .load(BacktestDataQuery {
                market_pair_id: 1,
                timeframe_type_id: 2,
                from: "2026-01-02 00:00:00",
                to: "2026-01-02 01:00:00",
                include_cash_flows: false,
                use_related_pairs: true,
                use_fundamentals: true,
                warmup_lookback: 200,
            })
            .await
    });

    assert!(matches!(
        result,
        Err(RepositoryError::NoMarketData("candles in selected range"))
    ));
}
