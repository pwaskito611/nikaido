#![allow(clippy::expect_used, clippy::indexing_slicing)]

use persisted_evaluation_page::kernel::config_input_parser::PersistedEvaluationPageInput;
use persisted_evaluation_page::process::load_persisted_evaluation_page::{
    PersistedEvaluationPageError, build_persisted_evaluation_page,
};
use serde_json::json;

fn input(pair_run_id: u64) -> PersistedEvaluationPageInput {
    PersistedEvaluationPageInput {
        run_id: 7,
        pair_run_id,
        page: 1,
        page_size: 10,
        cluster_count: 0,
        selected_cluster: 1,
        configuration_json: r#"{"initial_capital":1000,"capital_mode":"separate"}"#.to_owned(),
        market_type_name: "Forex".to_owned(),
    }
}

#[test]
fn builds_a_page_from_one_persisted_pair_run() {
    let persisted = json!({
        "pair_runs": [{
            "id": 11,
            "pair_name": "EUR/USD",
            "result": {
                "initial_capital": 1000,
                "ending_capital": 1000,
                "results": [],
                "order_history": [],
            }
        }]
    })
    .to_string();

    let page =
        build_persisted_evaluation_page(&persisted, &input(11)).expect("valid persisted pair page");

    assert_eq!(page["successful_pair_count"], 1);
    assert_eq!(page["result"]["pair"], "EUR/USD");
    assert_eq!(page["orders"]["data"].as_array().map(Vec::len), Some(0));
    assert_eq!(
        page["persisted_analysis_result"]["order_history"],
        json!([])
    );
    assert_eq!(page["persisted_analysis_result"]["results"], json!([]));
    assert!(page["result"].get("order_history").is_none());
    assert!(page["result"].get("results").is_none());
}

#[test]
fn rejects_pair_results_that_do_not_match_the_requested_single_pair() {
    let persisted = r#"{"pair_runs":[]}"#;

    assert_eq!(
        build_persisted_evaluation_page(persisted, &input(11)),
        Err(PersistedEvaluationPageError::InvalidEvaluation)
    );
}

#[test]
fn rejects_invalid_pagination_using_the_session_page_contract() {
    let persisted = r#"{"pair_runs":[{"id":11,"pair_name":"EUR/USD","result":{"initial_capital":1000,"results":[],"order_history":[]}}]}"#;
    let invalid_input = PersistedEvaluationPageInput {
        page_size: 51,
        ..input(11)
    };

    assert_eq!(
        build_persisted_evaluation_page(persisted, &invalid_input),
        Err(PersistedEvaluationPageError::InvalidPageOptions)
    );
}

#[test]
fn combines_compact_persisted_pairs_before_building_an_overall_page() {
    let persisted = r#"{"pair_runs":[{"id":11,"pair_name":"EUR/USD","result":{"initial_capital":1000,"ending_capital":1000,"results":[],"order_history":[]}}]}"#;
    let overall_input = input(0);

    let page = build_persisted_evaluation_page(persisted, &overall_input)
        .expect("valid persisted overall page");

    assert_eq!(page["successful_pair_count"], 1);
    assert_eq!(page["result"]["initial_capital"], json!(1000.0));
    assert_eq!(page["performance_metrics"]["closedTradeCount"], 0);
}
