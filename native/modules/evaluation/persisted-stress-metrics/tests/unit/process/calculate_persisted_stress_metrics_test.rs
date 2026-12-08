#![allow(clippy::expect_used, clippy::indexing_slicing)]

use persisted_stress_metrics::process::calculate_fluctuation_stress_metrics::{
    StressMetricsError, calculate_fluctuation_stress_metrics,
};
use serde_json::{Value, json};

fn result_json(order: Value) -> String {
    json!({
        "initial_capital": 1000.0,
        "pair": "EUR/USD",
        "execution_config": {
            "slippage_enabled": false
        },
        "order_history": [order],
    })
    .to_string()
}

fn profitable_order() -> Value {
    json!({
        "signal": "long",
        "entry_price": 100.0,
        "stop_loss": 90.0,
        "position_size": 1.0,
        "pnl_multiplier": 1.0,
        "close_date": "2024-01-01 01:00:00",
        "close_price": 120.0,
        "profit_loss": 20.0,
        "adverse_extreme": {"price": 110.0},
    })
}

#[test]
fn adjusts_profit_and_classifies_stress_exit() {
    let result = calculate_fluctuation_stress_metrics(&result_json(profitable_order()), 1.0)
        .expect("stress metrics should calculate");

    assert_eq!(result.baseline.values[0], 20.0);
    assert_eq!(result.scenario.values[0], 10.0);
    assert_eq!(result.scenario.values[4], 1.0);
    assert_eq!(result.scenario.values[7], 1.0);
    assert_eq!(result.scenario.values[17], 100.0);
    assert!(!result.scenario.has_profit_factor);
}

#[test]
fn applies_stop_loss_and_slippage_to_stressed_trade() {
    let mut order = profitable_order();
    order["execution_config"] = json!({"slippage_enabled": true});
    let mut result = json!({
        "initial_capital": 1000.0,
        "pair": "EUR/USD",
        "execution_config": {
            "slippage_enabled": true,
            "slippage_pips": 2.0,
            "slippage_pip_size": 0.5
        },
        "order_history": [order],
    });
    result["execution_config"]["slippage_pip_size"] = json!(0.5);

    let metrics = calculate_fluctuation_stress_metrics(&result.to_string(), 3.0)
        .expect("stressed stop-loss metrics should calculate");

    assert_eq!(metrics.scenario.values[0], -11.0);
    assert_eq!(metrics.scenario.values[5], 1.0);
    assert_eq!(metrics.scenario.values[7], 0.0);
}

#[test]
fn stresses_a_closed_trade_without_a_stop_loss() {
    let mut order = profitable_order();
    order["stop_loss"] = Value::Null;

    let metrics = calculate_fluctuation_stress_metrics(&result_json(order), 3.0)
        .expect("a missing stop-loss does not invalidate a closed trade");

    assert_eq!(metrics.scenario.values[0], -10.0);
    assert_eq!(metrics.scenario.values[5], 0.0);
    assert_eq!(metrics.scenario.values[7], 1.0);
}

#[test]
fn accepts_legacy_string_and_integer_slippage_flags() {
    for enabled in [json!("1"), json!(1), json!("0"), json!(0)] {
        let result = json!({
            "initial_capital": 1000.0,
            "pair": "EUR/USD",
            "execution_config": {
                "slippage_enabled": enabled,
                "slippage_pips": 0.0,
            },
            "order_history": [],
        });

        calculate_fluctuation_stress_metrics(&result.to_string(), 0.0)
            .expect("legacy boolean representations should be accepted");
    }
}

#[test]
fn ignores_an_unfilled_order_with_no_stop_loss() {
    let mut order = profitable_order();
    order["stop_loss"] = Value::Null;
    order["position_size"] = json!(0.0);
    order["close_date"] = Value::Null;
    order["close_price"] = Value::Null;
    order["profit_loss"] = json!(0.0);
    order["adverse_extreme"] = Value::Null;

    let metrics = calculate_fluctuation_stress_metrics(&result_json(order), 1.0)
        .expect("an unfilled order is ignored rather than invalidating the result");

    assert_eq!(metrics.baseline.values[4], 0.0);
    assert_eq!(metrics.scenario.values[4], 0.0);
}

#[test]
fn rejects_invalid_trade_inputs() {
    let mut order = profitable_order();
    order["position_size"] = json!(0.0);

    assert!(matches!(
        calculate_fluctuation_stress_metrics(&result_json(order), 1.0),
        Err(StressMetricsError::InvalidValue(path))
            if path == "order_history[0].position_size"
    ));
}

#[test]
fn rejects_malformed_nested_result() {
    let result = json!({
        "initial_capital": 1000.0,
        "order_history": [],
        "result": [],
    });

    assert!(matches!(
        calculate_fluctuation_stress_metrics(&result.to_string(), 0.0),
        Err(StressMetricsError::InvalidValue(path))
            if path == "result"
    ));
}

#[test]
fn identifies_invalid_numeric_field_without_exposing_its_value() {
    let mut order = profitable_order();
    order["entry_price"] = json!("invalid");

    assert!(matches!(
        calculate_fluctuation_stress_metrics(&result_json(order), 1.0),
        Err(StressMetricsError::InvalidValue(path))
            if path == "order_history[0].entry_price"
    ));
}
