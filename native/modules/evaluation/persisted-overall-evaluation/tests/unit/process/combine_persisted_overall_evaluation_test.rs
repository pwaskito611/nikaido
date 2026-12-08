#![allow(clippy::expect_used, clippy::indexing_slicing)]

use persisted_overall_evaluation::process::combine_persisted_overall_evaluation::{
    CombineOverallError, combine_persisted_overall_evaluation,
};

const SHARED_RESULTS: &str = r#"{
    "pair_runs": [
        {"id":1,"pair_name":"EUR/USD","result":{"initial_capital":100,"ending_capital":150,
            "results":[],"order_history":[{"id":1,"open_date":"2026-10-10 10:00:00",
                "close_date":"2026-10-10 11:00:00","signal":"long","entry_price":100,
                "stop_loss":90,"take_profit":120,"strategy_quantity":8,"quantity_unit":"units",
                "quantity_multiplier":1,"pnl_multiplier":1,"requested_position_size":8,
                "requested_initial_margin":0,"position_size":8,"remaining_entry_quantity":0,
                "remaining_position_size":0,"closed_position_size":8,"risk_amount":80,
                "requested_risk_amount":80,"cancelled_entry_quantity":0,
                "gross_realized_profit_loss":50,"trade_costs":{"commission":4},
                "realized_profit_loss":46,"profit_loss":46,"capital_at_open":100,
                "entry_fills":[{"quantity":8,"date":"2026-10-10 10:00:00",
                    "trade_costs":{"commission":2}}],
                "exit_fills":[{"quantity":8,"date":"2026-10-10 11:00:00",
                    "profit_loss":48,"gross_profit_loss":50,
                    "trade_costs":{"commission":2}}]}]}},
        {"id":2,"pair_name":"EUR/USD","result":{"initial_capital":100,"ending_capital":150,
            "results":[],"order_history":[{"id":1,"open_date":"2026-10-10 10:00:00",
                "close_date":"2026-10-10 11:00:00","signal":"long","entry_price":100,
                "stop_loss":90,"take_profit":120,"strategy_quantity":8,"quantity_unit":"units",
                "quantity_multiplier":1,"pnl_multiplier":1,"requested_position_size":8,
                "requested_initial_margin":0,"position_size":8,"remaining_entry_quantity":0,
                "remaining_position_size":0,"closed_position_size":8,"risk_amount":80,
                "requested_risk_amount":80,"cancelled_entry_quantity":0,
                "gross_realized_profit_loss":50,"trade_costs":{"commission":4},
                "realized_profit_loss":46,"profit_loss":46,"capital_at_open":100,
                "entry_fills":[{"quantity":8,"date":"2026-10-10 10:00:00",
                    "trade_costs":{"commission":2}}],
                "exit_fills":[{"quantity":8,"date":"2026-10-10 11:00:00",
                    "profit_loss":48,"gross_profit_loss":50,
                    "trade_costs":{"commission":2}}]}]}}
    ]
}"#;

const SHARED_CONFIGURATION: &str = r#"{
    "initial_capital":"100","capital_mode":"shared","timeframe_name":"1h",
    "from":"2026-10-10 00:00:00","to":"2026-10-12 23:59:59",
    "slippage_pips":"2.5","maximum_slippage":"4","minimum_slippage":"0",
    "trade_costs":{"enabled":"true","commission":{"enabled":"true",
        "method":"per_order","rate":2}}
}"#;

const SEPARATE_RESULTS: &str = r#"{
    "pair_runs": [
        {"id":3,"pair_name":"GBP/USD","result":{"initial_capital":80,"ending_capital":70,
            "evaluated_candle_count":3,
            "results":[{"candle":{"price_date":"2026-10-10 10:02:00"}}],
            "order_history":[{"id":1,"open_date":"2026-10-10 10:00:00",
                "close_date":"2026-10-10 10:03:00","signal":"long","entry_price":100,
                "stop_loss":90,"take_profit":120,"strategy_quantity":1,"quantity_unit":"units",
                "quantity_multiplier":1,"pnl_multiplier":1,"requested_position_size":1,
                "requested_risk_amount":10,"requested_initial_margin":0,
                "capital_at_open":80,"profit_loss":-10,"entry_fills":[],"exit_fills":[]}]}},
        {"id":4,"pair_name":"EUR/USD","result":{"initial_capital":20,"ending_capital":25,
            "evaluated_candle_count":4,
            "results":[{"candle":{"price_date":"2026-10-10 10:01:00"}}],
            "order_history":[{"id":2,"open_date":"2026-10-10 09:00:00",
                "close_date":"2026-10-10 10:00:00","signal":"long","entry_price":100,
                "stop_loss":90,"take_profit":120,"strategy_quantity":1,"quantity_unit":"units",
                "quantity_multiplier":1,"pnl_multiplier":1,"requested_position_size":1,
                "requested_risk_amount":10,"requested_initial_margin":0,
                "capital_at_open":20,"profit_loss":5,"entry_fills":[],"exit_fills":[]}]}}
    ]
}"#;

const SEPARATE_CONFIGURATION: &str = r#"{
    "initial_capital":100,"capital_mode":"separate","timeframe_name":"1h",
    "from":"2026-10-10 00:00:00","to":"2026-10-12 23:59:59"
}"#;

#[test]
fn shared_capital_scales_order_fills_costs_and_portfolio_metrics() {
    let response =
        combine_persisted_overall_evaluation(SHARED_RESULTS, SHARED_CONFIGURATION, "Forex", true)
            .expect("shared portfolio evaluation");
    let result = &response["result"];
    let orders = result["order_history"]
        .as_array()
        .expect("combined order history");

    assert_eq!(result["initial_capital"], 100.0);
    assert_eq!(result["ending_capital"], 152.0);
    assert_eq!(orders.len(), 2);
    for order in orders {
        assert!(
            (order["portfolio_allocation_factor"]
                .as_f64()
                .unwrap_or_default()
                - 0.6)
                .abs()
                < 1e-12
        );
        assert_eq!(order["profit_loss"], 26.0);
        assert_eq!(order["exit_fills"][0]["profit_loss"], 28.0);
    }
    assert_eq!(response["performance_metrics"]["closedTradeCount"], 2);
    assert_eq!(result["execution_config"]["slippage_pips"], 2.5);
}

#[test]
fn separate_capital_preserves_account_totals_and_decision_order() {
    let response = combine_persisted_overall_evaluation(
        SEPARATE_RESULTS,
        SEPARATE_CONFIGURATION,
        "Forex",
        true,
    )
    .expect("separate portfolio evaluation");
    let result = &response["result"];
    let decisions = result["results"].as_array().expect("combined decisions");
    let orders = result["order_history"]
        .as_array()
        .expect("combined order history");

    assert_eq!(result["initial_capital"], 100.0);
    assert_eq!(result["ending_capital"], 95.0);
    assert_eq!(result["evaluated_candle_count"], 7);
    assert_eq!(decisions.len(), 2);
    assert_eq!(decisions[0]["pair"], "EUR/USD");
    assert_eq!(orders[0]["id"], 2);
    assert_eq!(response["performance_metrics"]["closedTradeCount"], 2);
}

#[test]
fn omits_decisions_when_the_caller_requests_a_compact_result() {
    let response = combine_persisted_overall_evaluation(
        SEPARATE_RESULTS,
        SEPARATE_CONFIGURATION,
        "Forex",
        false,
    )
    .expect("compact portfolio evaluation");

    assert_eq!(response["result"]["results"], serde_json::json!([]));
    assert_eq!(response["performance_metrics"]["closedTradeCount"], 2);
}

#[test]
fn shared_capital_applies_cash_flows_and_drops_them_for_rejected_entries() {
    let result = r#"{
        "pair_runs":[{
            "id":5,"pair_name":"EUR/USD","result":{
                "initial_capital":100,"ending_capital":110,"results":[],
                "order_history":[{
                    "id":7,"open_date":"2026-10-10 10:00:00",
                    "close_date":"2026-10-10 11:00:00","signal":"long",
                    "entry_price":100,"stop_loss":90,"take_profit":120,
                    "strategy_quantity":1,"quantity_unit":"units","quantity_multiplier":1,
                    "pnl_multiplier":1,"requested_position_size":1,
                    "requested_initial_margin":0,"position_size":1,
                    "remaining_entry_quantity":0,"remaining_position_size":0,
                    "closed_position_size":1,"risk_amount":10,
                    "requested_risk_amount":10,"cancelled_entry_quantity":0,
                    "gross_realized_profit_loss":10,"trade_costs":{},
                    "realized_profit_loss":10,"profit_loss":10,"capital_at_open":100,
                    "entry_fills":[],"exit_fills":[]
                }],
                "cash_flows":[{"order_id":7,"recognized_at":"2026-10-10 10:30:00",
                    "amount":20}]
            }
        }]
    }"#;
    let configuration = r#"{
        "initial_capital":100,"capital_mode":"shared","timeframe_name":"1h",
        "from":"2026-10-10 00:00:00","to":"2026-10-12 23:59:59"
    }"#;
    let response = combine_persisted_overall_evaluation(result, configuration, "Forex", true)
        .expect("shared evaluation with a cash flow");

    assert_eq!(response["result"]["ending_capital"], 130.0);
    assert_eq!(response["result"]["cash_flow_total"], 20.0);
    assert_eq!(
        response["result"]["cash_flows"].as_array().map(Vec::len),
        Some(1)
    );

    let rejected_result = r#"{
        "pair_runs":[{
            "id":6,"pair_name":"EUR/USD","result":{
                "initial_capital":10,"ending_capital":10,"results":[],
                "order_history":[{
                    "id":8,"open_date":"2026-10-10 10:00:00",
                    "close_date":"2026-10-10 11:00:00","signal":"long",
                    "entry_price":100,"stop_loss":90,"take_profit":120,
                    "strategy_quantity":1,"quantity_unit":"units","quantity_multiplier":1,
                    "pnl_multiplier":1,"requested_position_size":1,
                    "requested_initial_margin":0,"position_size":1,
                    "remaining_entry_quantity":0,"remaining_position_size":0,
                    "closed_position_size":1,"risk_amount":10,
                    "requested_risk_amount":10,"cancelled_entry_quantity":0,
                    "gross_realized_profit_loss":10,"trade_costs":{"commission":10},
                    "realized_profit_loss":0,"profit_loss":0,"capital_at_open":10,
                    "entry_fills":[{"quantity":1,"date":"2026-10-10 10:00:00",
                        "trade_costs":{"commission":10}}],
                    "exit_fills":[]
                }],
                "cash_flows":[{"order_id":8,"recognized_at":"2026-10-10 10:30:00",
                    "amount":20}]
            }
        }]
    }"#;
    let rejected_configuration = r#"{
        "initial_capital":10,"capital_mode":"shared","timeframe_name":"1h",
        "from":"2026-10-10 00:00:00","to":"2026-10-12 23:59:59",
        "trade_costs":{"enabled":true,"commission":{"enabled":true,
            "method":"per_order","rate":10}}
    }"#;
    let rejected = combine_persisted_overall_evaluation(
        rejected_result,
        rejected_configuration,
        "Forex",
        true,
    )
    .expect("shared evaluation with a rejected entry");

    assert_eq!(rejected["result"]["ending_capital"], 10.0);
    assert_eq!(rejected["result"]["cash_flow_total"], 0.0);
    assert_eq!(
        rejected["result"]["cash_flows"].as_array().map(Vec::len),
        Some(0)
    );
    assert_eq!(
        rejected["result"]["order_history"][0]["portfolio_entry_rejected"],
        true
    );
}

#[test]
fn rejects_unsupported_portfolio_modes_and_empty_pair_runs() {
    assert_eq!(
        combine_persisted_overall_evaluation(
            r#"{"pair_runs":[]}"#,
            r#"{"initial_capital":100,"capital_mode":"separate"}"#,
            "Forex",
            true,
        ),
        Err(CombineOverallError::InvalidEvaluation)
    );
    assert_eq!(
        combine_persisted_overall_evaluation(
            SEPARATE_RESULTS,
            r#"{"initial_capital":100,"capital_mode":"unknown"}"#,
            "Forex",
            true,
        ),
        Err(CombineOverallError::InvalidConfiguration)
    );
}
