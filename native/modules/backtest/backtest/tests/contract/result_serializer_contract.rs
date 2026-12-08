#![allow(clippy::expect_used)]

use run_backtest::process::backtest_result_serializer::serialize_backtest_result;
use run_backtest::process::run_backtest_runtime::BacktestRuntimeResult;
use run_backtest::repo::market_data_snapshot::{MarketDataSnapshot, Money, Price, Quantity};

#[test]
fn serializes_result_metadata_with_the_legacy_laravel_shape() {
    let snapshot = MarketDataSnapshot {
        market_pair_id: 7,
        base: "EUR".to_string(),
        quote: "USD".to_string(),
        timeframe_name: "1h".to_string(),
        quantity_unit: "lot".to_string(),
        contract_size: 100 * numerical::fixed_point::SCALE,
        tick_size: Price(numerical::fixed_point::SCALE / 10_000),
        tick_value: Money(numerical::fixed_point::SCALE),
        minimum_quantity: Quantity(numerical::fixed_point::SCALE),
        quantity_step: Quantity(numerical::fixed_point::SCALE),
        initial_margin_rate: numerical::fixed_point::SCALE / 10,
        candles: Vec::new(),
        cash_flows: Vec::new(),
        strategy_cash_flows: Vec::new(),
        related_pairs: Vec::new(),
        fundamental_observations: Vec::new(),
        news_items: Vec::new(),
    };
    let result = BacktestRuntimeResult {
        initial_capital: 10_000.0,
        ending_capital: 10_000.0,
        gross_realized_profit_loss: 0.0,
        realized_profit_loss: 0.0,
        total_trade_costs: 0.0,
        cash_flow_total: 0.0,
        evaluated_candle_count: 0,
        cash_flows: Vec::new(),
        results: Vec::new(),
        order_history: Vec::new(),
    };

    let payload = serialize_backtest_result(
        &snapshot,
        "2026-10-09 00:00:00.123456",
        "2026-10-09 23:59:59.654321",
        r#"{"slippage_enabled":false}"#,
        &result,
    )
    .expect("valid result");

    assert_eq!(
        payload.get("pair"),
        Some(&serde_json::Value::String("EUR/USD".to_string()))
    );
    assert_eq!(
        payload.get("from"),
        Some(&serde_json::Value::String(
            "2026-10-09 00:00:00".to_string()
        ))
    );
    assert_eq!(
        payload.get("quantity_multiplier"),
        Some(&serde_json::Value::from(100.0))
    );
    assert_eq!(
        payload
            .get("execution_config")
            .and_then(|value| value.get("slippage_enabled")),
        Some(&serde_json::Value::from(false))
    );
}
