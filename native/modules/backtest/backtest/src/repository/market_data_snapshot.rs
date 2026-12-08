//! Typed market-data snapshot returned by the data repository.
//! Financial values are fixed-point `i64` at `SCALE = 1e8`.
//! `f64` survives only on non-financial scores (News) — never on a
//! price/quantity/money path.

// === Domain newtypes (prevent mixing price, quantity, money) ===

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct Price(pub i64);

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct Quantity(pub i64);

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct Money(pub i64);

// === Closed sets shared across the service's layers ===

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum VolumeType {
    None = 0,
    Traded = 1,
    Tick = 2,
    Other = 3,
}

impl VolumeType {
    pub fn from_db(value: Option<&str>) -> Self {
        // Step: map the DB string to a closed set. Unknown becomes `Other`,
        // never `None` (which means "no volume type recorded").
        match value {
            None => VolumeType::None,
            Some("traded") => VolumeType::Traded,
            Some("tick") => VolumeType::Tick,
            Some(_) => VolumeType::Other,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CashFlowEventType {
    Unknown = 0,
    DividendAdjustment = 1,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CashFlowStatus {
    Unknown = 0,
    Confirmed = 1,
    Paid = 2,
}

// === Snapshot component types ===

#[derive(Clone, Debug)]
pub struct Candle {
    pub open: Option<Price>,
    pub high: Option<Price>,
    pub low: Option<Price>,
    pub close: Option<Price>,
    pub bid_open: Option<Price>,
    pub bid_high: Option<Price>,
    pub bid_low: Option<Price>,
    pub bid_close: Option<Price>,
    pub ask_open: Option<Price>,
    pub ask_high: Option<Price>,
    pub ask_low: Option<Price>,
    pub ask_close: Option<Price>,
    pub volume: Option<Quantity>,
    pub volume_type: VolumeType,
    pub timestamp: String,
    pub timestamp_micros: i64,
    pub id: u64,
}

#[derive(Clone, Debug)]
pub struct CashFlow {
    pub id: i64,
    pub event_type: CashFlowEventType,
    pub status: CashFlowStatus,
    pub ex_date_timestamp_micros: i64,
    pub available_timestamp_micros: i64,
    pub amount_per_unit: Money,
}

#[derive(Clone, Debug)]
pub struct StrategyCashFlowData {
    pub id: i64,
    pub market_pair_id: u64,
    pub event_type: String,
    pub status: String,
    pub announced_at_timestamp_micros: Option<i64>,
    pub ex_date_timestamp_micros: Option<i64>,
    pub record_date_timestamp_micros: Option<i64>,
    pub payable_at_timestamp_micros: Option<i64>,
    pub available_at_timestamp_micros: i64,
    pub visible_at_timestamp_micros: i64,
    pub amount_per_unit: Money,
    pub source: String,
}

#[derive(Clone, Debug)]
pub struct RelatedPairMarketData {
    pub market_pair_id: u64,
    pub timeframe_type_id: u64,
    pub base: String,
    pub quote: String,
    pub candles: Vec<Candle>,
}

#[derive(Clone, Debug)]
pub struct FundamentalObservationData {
    pub id: u64,
    pub fundamental_id: u64,
    pub market_pair_id: u64,
    pub fundamental_name: String,
    pub category: String,
    pub code: String,
    pub name: String,
    pub value_json: String,
    pub datetime_timestamp_micros: i64,
    pub released_at_timestamp_micros: i64,
    pub visible_at_timestamp_micros: i64,
}

#[derive(Clone, Debug)]
pub struct NewsItemData {
    pub id: u64,
    pub market_pair_id: u64,
    pub source: String,
    pub title: String,
    pub content: String,
    pub published_at_timestamp_micros: i64,
    pub available_at_timestamp_micros: i64,
    pub impact_starts_at_timestamp_micros: i64,
    pub impact_ends_at_timestamp_micros: i64,
    /// Non-financial scoring fields stay `f64`: they never feed the price /
    /// quantity / money computation path, so the fixed-point rule does not
    /// apply to them.
    pub relevance_score: f64,
    pub impact_score: f64,
    pub confidence_score: f64,
    pub assessment_method: String,
}

#[derive(Clone, Debug)]
pub struct MarketDataSnapshot {
    pub market_pair_id: u64,
    pub base: String,
    pub quote: String,
    pub timeframe_name: String,
    pub quantity_unit: String,
    /// Fixed-point ratio (`i64` at `SCALE`).
    pub contract_size: i64,
    pub tick_size: Price,
    pub tick_value: Money,
    pub minimum_quantity: Quantity,
    pub quantity_step: Quantity,
    /// Fixed-point ratio (`i64` at `SCALE`).
    pub initial_margin_rate: i64,
    pub candles: Vec<Candle>,
    pub cash_flows: Vec<CashFlow>,
    pub strategy_cash_flows: Vec<StrategyCashFlowData>,
    pub related_pairs: Vec<RelatedPairMarketData>,
    pub fundamental_observations: Vec<FundamentalObservationData>,
    pub news_items: Vec<NewsItemData>,
}

#[cfg(test)]
mod tests {
    use super::VolumeType;

    #[test]
    fn database_volume_mapping_keeps_unknown_values_distinct_from_missing() {
        assert_eq!(VolumeType::from_db(None), VolumeType::None);
        assert_eq!(VolumeType::from_db(Some("traded")), VolumeType::Traded);
        assert_eq!(VolumeType::from_db(Some("future-value")), VolumeType::Other);
    }
}
