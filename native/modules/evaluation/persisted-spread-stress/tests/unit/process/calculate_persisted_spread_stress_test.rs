#![allow(clippy::expect_used, clippy::indexing_slicing)]

use persisted_spread_stress::process::calculate_persisted_spread_stress::{
    SpreadStressError, calculate_persisted_spread_stress,
};
use serde_json::Value;

fn result_json(order: Value, decisions: Vec<Value>) -> String {
    serde_json::json!({
        "result": {
            "pair": "EUR/USD",
            "results": decisions,
            "order_history": [order],
        }
    })
    .to_string()
}

fn order() -> Value {
    serde_json::json!({
        "id": 7,
        "pair": "EUR/USD",
        "signal": "long",
        "open_date": "2024-01-01 00:00:00",
        "close_date": "2024-01-01 01:00:00",
        "entry_price": 1.1000,
        "position_size": 100.0,
        "closed_position_size": 100.0,
        "remaining_position_size": 0.0,
        "pnl_multiplier": 1.0,
        "profit_loss": 10.0,
        "realized_profit_loss": 10.0,
        "close_reason": "take_profit",
        "entry_fills": [{
            "date": "2024-01-01 00:00:00",
            "source": "open",
            "quantity": 100.0
        }],
        "exit_fills": [{
            "date": "2024-01-01 01:00:00",
            "source": "close"
        }]
    })
}

fn decision(date: &str, phase: &str, bid: f64, ask: f64) -> Value {
    serde_json::json!({
        "pair": "EUR/USD",
        "candle": {
            "price_date": date,
            "intrabar_phase": phase,
            "bid_open": bid,
            "ask_open": ask
        }
    })
}

#[test]
fn calculates_observed_entry_and_active_spreads() {
    let result = calculate_persisted_spread_stress(
        &result_json(
            order(),
            vec![
                decision("2024-01-01 00:00:00", "open", 1.1000, 1.1002),
                decision("2024-01-01 01:00:00", "close", 1.1010, 1.1014),
            ],
        ),
        1.0,
        false,
    )
    .expect("spread stress should calculate");

    assert_eq!(result["trades_with_observed_spread"], 1);
    let entry_spread = result["trades"][0]["entry_spread_pips"]
        .as_f64()
        .expect("entry spread is numeric");
    let maximum_spread = result["trades"][0]["maximum_spread_pips"]
        .as_f64()
        .expect("maximum spread is numeric");
    assert!((entry_spread - 2.0).abs() < 1e-9);
    assert!((maximum_spread - 4.0).abs() < 1e-9);
    assert_eq!(result["additional_entry_cost"], 0.005);
    assert_eq!(result["additional_exit_cost"], 0.005);
}

#[test]
fn uses_persisted_spread_extremes_without_intrabar_decisions() {
    let mut trade = order();
    trade["entry_spread"] = serde_json::json!(0.0002);
    trade["minimum_spread"] = serde_json::json!(0.0002);
    trade["maximum_spread"] = serde_json::json!(0.0004);
    trade["has_observed_spread"] = serde_json::json!(true);

    let result = calculate_persisted_spread_stress(&result_json(trade, vec![]), 1.0, false)
        .expect("persisted spread summary should be sufficient");

    assert_eq!(result["trades_with_observed_spread"], 1);
    assert_eq!(result["trades"][0]["entry_spread_pips"], 2.0);
    assert_eq!(result["trades"][0]["minimum_spread_pips"], 2.0);
    assert_eq!(result["trades"][0]["maximum_spread_pips"], 4.0);
}

#[test]
fn evaluates_all_pair_orders_in_a_persisted_overall_result() {
    let mut euro_dollar = order();
    euro_dollar["entry_spread"] = serde_json::json!(0.0002);
    euro_dollar["minimum_spread"] = serde_json::json!(0.0002);
    euro_dollar["maximum_spread"] = serde_json::json!(0.0004);
    euro_dollar["has_observed_spread"] = serde_json::json!(true);

    let mut dollar_yen = order();
    dollar_yen["id"] = serde_json::json!(8);
    dollar_yen["pair"] = serde_json::json!("USD/JPY");
    dollar_yen["entry_spread"] = serde_json::json!(0.02);
    dollar_yen["minimum_spread"] = serde_json::json!(0.02);
    dollar_yen["maximum_spread"] = serde_json::json!(0.04);
    dollar_yen["has_observed_spread"] = serde_json::json!(true);

    let input = serde_json::json!({
        "result": {
            "pair": "Overall · Forex",
            "successful_pair_count": 2,
            "results": [],
            "order_history": [euro_dollar, dollar_yen]
        }
    })
    .to_string();

    let result = calculate_persisted_spread_stress(&input, 1.0, false)
        .expect("overall spread stress should process each pair");

    assert_eq!(result["trades_with_observed_spread"], 2);
    assert_eq!(
        result["trades"]
            .as_array()
            .expect("trades are present")
            .len(),
        2
    );
    assert_eq!(result["trades"][0]["pair"], "EUR/USD");
    assert_eq!(result["trades"][1]["pair"], "USD/JPY");
}

#[test]
fn reports_spread_triggered_stop_loss_and_synthetic_trades() {
    let mut trade = order();
    trade["adverse_extreme"] = serde_json::json!({"price": 1.0998});
    trade["stop_loss"] = serde_json::json!(1.0998);

    let result = calculate_persisted_spread_stress(&result_json(trade, vec![]), 1.0, true)
        .expect("synthetic spread should calculate");

    assert_eq!(result["trades"][0]["stop_loss_touched"], true);
    assert_eq!(result["trades"][0]["stop_loss_triggered_by_spread"], true);
    assert_eq!(result["trades"][0]["synthetic"], true);
    let scenario_pnl = result["trades"][0]["scenario_profit_loss"]
        .as_f64()
        .expect("scenario P&L is numeric");
    assert!((scenario_pnl - 9.97).abs() < 1e-9);
}

#[test]
fn rejects_missing_observed_spread_without_synthetic_mode() {
    let error = calculate_persisted_spread_stress(&result_json(order(), vec![]), 1.0, false)
        .expect_err("missing spread should be rejected");

    assert_eq!(error, SpreadStressError::NoObservedSpread);
}
