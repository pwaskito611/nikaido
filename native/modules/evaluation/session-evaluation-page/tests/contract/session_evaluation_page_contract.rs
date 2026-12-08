#![allow(clippy::expect_used)]

use serde_json::{Value, json};
use session_evaluation_page::action::build_session_evaluation_page_action::{
    SessionEvaluationPageInput, build_session_evaluation_page_action,
};

fn fixture() -> String {
    let decisions = (0..120)
        .map(|index| {
            let hour = index / 60;
            let minute = index % 60;
            json!({
                "candle": {
                    "price_date": format!("2026-10-12 {hour:02}:{minute:02}:00")
                },
                "pair": "EUR/USD",
                "signal": "long",
            })
        })
        .collect::<Vec<_>>();
    let orders = (0..60)
        .map(|index| {
            json!({
                "id": index + 1,
                "pair": "EUR/USD",
                "signal": "long",
                "open_date": "2026-10-12 01:00:00",
                "close_date": "2026-10-12 02:00:00",
                "profit_loss": 1,
                "realized_profit_loss": 1,
                "capital_after_close": 1001 + index,
                "trade_costs": { "commission": 0.5 },
                "portfolio_entry_rejected": false,
                "exit_fills": [
                    {
                        "date": "2026-10-12 01:30:00",
                        "capital_after": 1000,
                        "fill_payload": "discard",
                    },
                    {
                        "date": "2026-10-12 02:00:00",
                        "capital_after": 1001,
                        "fill_payload": "discard",
                    },
                ],
            })
        })
        .collect::<Vec<_>>();
    json!({
        "pair": "EUR/USD",
        "initial_capital": 1000,
        "ending_capital": 1060,
        "evaluated_candle_count": 123,
        "timeframe": "1h",
        "from": "2026-10-12 00:00:00",
        "to": "2026-10-13 00:00:00",
        "execution_config": {
            "trade_costs": {
                "enabled": true,
                "components": { "commission": { "enabled": true } },
            },
        },
        "results": decisions,
        "order_history": orders,
        "cash_flows": [],
    })
    .to_string()
}

#[test]
fn returns_bounded_rows_metrics_and_downsampled_chart() {
    let output = build_session_evaluation_page_action(&SessionEvaluationPageInput {
        result_json: &fixture(),
        page: 2,
        page_size: 50,
        cluster_count: 0,
        selected_cluster: 1,
        output_capacity: 100_000,
    })
    .expect("valid page");
    let page: Value = serde_json::from_str(&output.json).expect("valid output JSON");

    assert_eq!(output.output_size, output.json.len());
    assert!(
        page.get("result")
            .and_then(|value| value.get("results"))
            .is_none()
    );
    assert!(
        page.get("result")
            .and_then(|value| value.get("order_history"))
            .is_none()
    );
    assert_eq!(page.get("opened_order_count"), Some(&json!(60)));
    assert_eq!(page.get("closed_order_count"), Some(&json!(60)));
    assert_eq!(page.get("evaluated_candle_count"), Some(&json!(123)));
    assert_eq!(page.get("total_additional_trade_costs"), Some(&json!(30.0)));
    assert_eq!(
        page.get("orders")
            .and_then(|orders| orders.get("data"))
            .and_then(Value::as_array)
            .map(Vec::len),
        Some(10)
    );
    assert_eq!(
        page.get("decisions")
            .and_then(|decisions| decisions.get("data"))
            .and_then(Value::as_array)
            .map(Vec::len),
        Some(50)
    );
    let chart_points = page
        .get("capital_chart")
        .and_then(|chart| chart.get("points"))
        .and_then(Value::as_str)
        .expect("chart points");
    assert!(chart_points.split(' ').count() <= 50);
}

#[test]
fn cluster_selection_limits_orders_and_uses_preceding_capital() {
    let result_json = json!({
        "pair": "EUR/USD",
        "initial_capital": 1000,
        "results": [
            { "candle": { "price_date": "2026-10-12 00:00:00" } },
            { "candle": { "price_date": "2026-10-12 01:00:00" } },
            { "candle": { "price_date": "2026-10-12 02:00:00" } },
            { "candle": { "price_date": "2026-10-12 03:00:00" } },
        ],
        "order_history": [
            {
                "id": 1,
                "open_date": "2026-10-12 00:00:00",
                "close_date": "2026-10-12 01:00:00",
                "capital_after_close": 900,
                "profit_loss": -100,
                "exit_fills": [],
            },
            {
                "id": 2,
                "open_date": "2026-10-12 02:00:00",
                "close_date": "2026-10-12 03:00:00",
                "capital_after_close": 1100,
                "profit_loss": 200,
                "exit_fills": [],
            },
        ],
    })
    .to_string();
    let output = build_session_evaluation_page_action(&SessionEvaluationPageInput {
        result_json: &result_json,
        page: 1,
        page_size: 10,
        cluster_count: 2,
        selected_cluster: 2,
        output_capacity: 100_000,
    })
    .expect("valid page");
    let page: Value = serde_json::from_str(&output.json).expect("valid output JSON");

    assert_eq!(page.get("order_count"), Some(&json!(1)));
    assert_eq!(
        page.get("cluster_analysis")
            .and_then(|summary| summary.get("capital_start")),
        Some(&json!(900.0))
    );
    assert_eq!(
        page.get("cluster_analysis")
            .and_then(|summary| summary.get("capital_end")),
        Some(&json!(1100.0))
    );
}
