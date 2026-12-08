#![allow(clippy::expect_used)]

use super::run_backtest_runtime;
use super::tests::config;
use crate::process::backtest_result_serializer::serialize_backtest_result;
use crate::repo::market_data_snapshot::{
    Candle, MarketDataSnapshot, Money, Price, Quantity, VolumeType,
};

fn snapshot() -> MarketDataSnapshot {
    let scale = numerical::fixed_point::SCALE;
    MarketDataSnapshot {
        market_pair_id: 7,
        base: "AAA".to_string(),
        quote: "BBB".to_string(),
        timeframe_name: "1h".to_string(),
        quantity_unit: "units".to_string(),
        contract_size: scale,
        tick_size: Price(1),
        tick_value: Money(1),
        minimum_quantity: Quantity(1),
        quantity_step: Quantity(1),
        initial_margin_rate: 0,
        candles: (0..201)
            .map(|index| {
                let close = if index == 199 {
                    130 * scale
                } else if index == 200 {
                    180 * scale
                } else {
                    100 * scale
                };
                let open = if index == 200 {
                    130 * scale
                } else {
                    100 * scale
                };
                let high = if index == 200 { 195 * scale } else { close };
                let low = if index == 200 {
                    125 * scale
                } else {
                    99 * scale
                };
                Candle {
                    open: Some(Price(open)),
                    high: Some(Price(high)),
                    low: Some(Price(low)),
                    close: Some(Price(close)),
                    bid_open: None,
                    bid_high: None,
                    bid_low: None,
                    bid_close: None,
                    ask_open: None,
                    ask_high: None,
                    ask_low: None,
                    ask_close: None,
                    volume: None,
                    volume_type: VolumeType::None,
                    timestamp: format!("2026-10-09 {:02}:{:02}:00", index / 60, index % 60),
                    timestamp_micros: i64::from(index + 1),
                    id: u64::try_from(index + 11).unwrap_or(11),
                }
            })
            .collect(),
        cash_flows: Vec::new(),
        strategy_cash_flows: Vec::new(),
        related_pairs: Vec::new(),
        fundamental_observations: Vec::new(),
        news_items: Vec::new(),
    }
}

#[test]
fn runs_a_strategy_through_intrabar_events_and_serializes_the_result() {
    let snapshot = snapshot();
    let mut runtime_config = config();
    runtime_config.to_timestamp_micros = 201;
    runtime_config.manage_open_orders_until_timestamp_micros = 201;
    let result = run_backtest_runtime(&snapshot, &runtime_config, 3)
        .expect("runtime completes the strategy backtest");

    assert_eq!(result.evaluated_candle_count, 201);
    assert!(
        result
            .results
            .iter()
            .all(|decision| decision.signal != "none")
    );
    assert!(result.results.len() < 201 * 7);
    assert_eq!(result.order_history.len(), 1);
    let order = result
        .order_history
        .first()
        .expect("the strategy opens one order");
    assert_eq!(order.signal, "long");
    assert_eq!(order.close_reason.as_deref(), Some("take_profit"));
    assert_eq!(order.remaining_position_size, 0.0);
    assert!(result.realized_profit_loss > 0.0);
    assert!(order.closest_to_stop_loss.is_some());
    assert!(order.closest_to_take_profit.is_some());
    assert!(order.adverse_extreme.is_some());
    assert!(order.favorable_extreme.is_some());
    assert_eq!(order.has_observed_spread, Some(false));
    assert_eq!(order.minimum_spread, None);

    let payload = serialize_backtest_result(
        &snapshot,
        "2026-10-09 00:00:00.000000",
        "2026-10-09 23:59:59.000000",
        r#"{"slippage_enabled":false}"#,
        &result,
    )
    .expect("runtime result serializes");
    let serialized_order = payload
        .get("order_history")
        .and_then(serde_json::Value::as_array)
        .and_then(|orders| orders.first())
        .expect("one order is serialized");
    assert!(serialized_order.get("_entry_decision_index").is_none());
    assert!(
        serialized_order
            .get("adverse_extreme")
            .is_some_and(|observation| !observation.is_null())
    );
    assert_eq!(
        payload.get("pair"),
        Some(&serde_json::Value::String("AAA/BBB".to_string()))
    );
    assert_eq!(
        payload
            .get("order_history")
            .and_then(serde_json::Value::as_array)
            .map(Vec::len),
        Some(1)
    );
}

#[test]
fn manages_an_open_position_after_its_range_without_rejecting_later_entries() {
    let mut snapshot = snapshot();
    let scale = numerical::fixed_point::SCALE;
    let range_end_candle = snapshot
        .candles
        .get_mut(200)
        .expect("range-ending candle exists");
    range_end_candle.close = Some(Price(160 * scale));
    range_end_candle.high = Some(Price(160 * scale));
    range_end_candle.low = Some(Price(125 * scale));
    snapshot.candles.push(Candle {
        open: Some(Price(160 * scale)),
        high: Some(Price(195 * scale)),
        low: Some(Price(150 * scale)),
        close: Some(Price(180 * scale)),
        bid_open: None,
        bid_high: None,
        bid_low: None,
        bid_close: None,
        ask_open: None,
        ask_high: None,
        ask_low: None,
        ask_close: None,
        volume: None,
        volume_type: VolumeType::None,
        timestamp: "2026-10-09 03:21:00".to_string(),
        timestamp_micros: 202,
        id: 212,
    });
    let mut runtime_config = config();
    runtime_config.to_timestamp_micros = 201;
    runtime_config.manage_open_orders_until_timestamp_micros = 202;

    let result = run_backtest_runtime(&snapshot, &runtime_config, 3)
        .expect("runtime manages open positions after the entry range");

    assert_eq!(result.order_history.len(), 1);
    let order = result
        .order_history
        .first()
        .expect("the range creates one order");
    assert_eq!(order.close_date.as_deref(), Some("2026-10-09 03:21:00"));
    assert!(
        result
            .results
            .iter()
            .filter(|decision| decision.candle.price_date == "2026-10-09 03:21:00")
            .all(|decision| decision.entry_order_status != "rejected")
    );
}
