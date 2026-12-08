#![allow(clippy::expect_used)]

use monte_carlo::kernel::config_input_parser::{
    PersistedMonteCarloInput, PersistedOverallMonteCarloInput,
};
use monte_carlo::process::persisted_monte_carlo::{
    MonteCarloSettings, PersistedMonteCarloError, prepare_persisted_monte_carlo,
    prepare_persisted_overall_monte_carlo,
};

fn input(method: i32, risk_model: i32, trades_per_simulation: u64) -> PersistedMonteCarloInput {
    PersistedMonteCarloInput {
        run_id: 1,
        pair_run_id: 2,
        simulation_count: 10,
        trades_per_simulation,
        method,
        risk_model,
        initial_capital: 100.0,
        drawdown_threshold_percent: 20.0,
        random_seed: 7,
    }
}

fn settings(method: i32, risk_model: i32, trades_per_simulation: u64) -> MonteCarloSettings {
    MonteCarloSettings::from(&input(method, risk_model, trades_per_simulation))
}

#[test]
fn loads_only_closed_trade_values_and_defaults_sample_size_to_all_trades() {
    let result_json = r#"{
        "order_history": [
            {"close_date": null, "profit_loss": "not numeric"},
            {"close_date": "2026-10-12", "profit_loss": 10.0},
            {"close_date": "2026-10-13", "profit_loss": -5.0}
        ]
    }"#;

    let prepared = prepare_persisted_monte_carlo(result_json, &settings(1, 0, 0))
        .expect("valid persisted trades");

    assert_eq!(prepared.trades_per_simulation, 2);
    assert_eq!(prepared.input.trades.len(), 2);
    assert_eq!(
        prepared
            .input
            .trades
            .first()
            .expect("first closed trade")
            .profit_loss,
        10.0
    );
    assert_eq!(
        prepared
            .input
            .trades
            .get(1)
            .expect("second closed trade")
            .profit_loss,
        -5.0
    );
}

#[test]
fn validates_opening_capital_only_for_compounded_return() {
    let result_json = r#"{"order_history":[{"close_date":"2026-10-12","profit_loss":10.0,"capital_at_open":0.0}]}"#;

    assert_eq!(
        prepare_persisted_monte_carlo(result_json, &settings(1, 1, 0)).err(),
        Some(PersistedMonteCarloError::InvalidTrade)
    );
}

#[test]
fn loads_opening_capital_for_compounded_closed_trades() {
    let result_json = r#"{"order_history":[{"close_date":"2026-10-12","profit_loss":10.0,"capital_at_open":100.0}]}"#;

    let prepared = prepare_persisted_monte_carlo(result_json, &settings(1, 1, 0))
        .expect("valid compounded persisted trade");

    assert_eq!(
        prepared
            .input
            .trades
            .first()
            .expect("closed compounded trade")
            .capital_at_open,
        Some(100.0)
    );
}

#[test]
fn rejects_non_numeric_profit_loss_on_closed_trades() {
    let result_json = r#"{"order_history":[{"close_date":"2026-10-12","profit_loss":"10"}]}"#;

    assert_eq!(
        prepare_persisted_monte_carlo(result_json, &settings(1, 0, 0)).err(),
        Some(PersistedMonteCarloError::InvalidTrade)
    );
}

#[test]
fn reports_empty_closed_trade_samples() {
    let result_json = r#"{"order_history":[{"close_date":null,"profit_loss":10.0}]}"#;

    assert_eq!(
        prepare_persisted_monte_carlo(result_json, &settings(1, 0, 0)).err(),
        Some(PersistedMonteCarloError::NoClosedTrades)
    );
}

#[test]
fn rejects_malformed_persisted_evaluation_data() {
    assert_eq!(
        prepare_persisted_monte_carlo(r#"{"order_history":{}}"#, &settings(1, 0, 0)).err(),
        Some(PersistedMonteCarloError::InvalidEvaluation)
    );
}

#[test]
fn shuffle_must_use_the_complete_persisted_trade_sample() {
    let result_json = r#"{"order_history":[{"close_date":"2026-10-12","profit_loss":10.0},{"close_date":"2026-10-13","profit_loss":-5.0}]}"#;

    assert_eq!(
        prepare_persisted_monte_carlo(result_json, &settings(0, 0, 1)).err(),
        Some(PersistedMonteCarloError::InvalidConfiguration)
    );
}

#[test]
fn combines_persisted_pair_results_before_overall_monte_carlo_preparation() {
    let persisted_results = r#"{
        "pair_runs":[{
            "id":3,
            "pair_name":"GBP/USD",
            "result":{
                "initial_capital":80,
                "ending_capital":70,
                "order_history":[{
                    "id":1,
                    "open_date":"2026-10-10 10:00:00",
                    "close_date":"2026-10-10 10:03:00",
                    "signal":"long",
                    "entry_price":100,
                    "stop_loss":90,
                    "take_profit":120,
                    "strategy_quantity":1,
                    "quantity_unit":"units",
                    "quantity_multiplier":1,
                    "pnl_multiplier":1,
                    "requested_position_size":1,
                    "requested_risk_amount":10,
                    "requested_initial_margin":0,
                    "position_size":1,
                    "capital_at_open":80,
                    "profit_loss":-10,
                    "entry_fills":[],
                    "exit_fills":[]
                }]
            }
        }]
    }"#;
    let configuration = r#"{"initial_capital":80,"capital_mode":"separate","timeframe_name":"1h","from":"2026-10-10 00:00:00","to":"2026-10-12 23:59:59"}"#;
    let overall_input = PersistedOverallMonteCarloInput {
        run_id: 1,
        pair_run_id: 0,
        simulation_count: 10,
        trades_per_simulation: 0,
        method: 1,
        risk_model: 1,
        initial_capital: 100.0,
        drawdown_threshold_percent: 20.0,
        random_seed: 7,
        configuration_json: configuration.to_owned(),
        market_type_name: "Forex".to_owned(),
    };

    let prepared = prepare_persisted_overall_monte_carlo(
        persisted_results,
        &overall_input.configuration_json,
        &overall_input.market_type_name,
        &MonteCarloSettings::from(&overall_input),
    )
    .expect("combined overall trades");

    assert_eq!(prepared.trades_per_simulation, 1);
    let trade = prepared.input.trades.first().expect("overall closed trade");
    assert_eq!(trade.profit_loss, -10.0);
    assert_eq!(trade.capital_at_open, Some(80.0));
}
