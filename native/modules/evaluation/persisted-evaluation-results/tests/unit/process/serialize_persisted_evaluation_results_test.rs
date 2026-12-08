#![allow(clippy::expect_used, clippy::indexing_slicing)]

use persisted_evaluation_results::process::serialize_persisted_evaluation_results::serialize_persisted_evaluation_results;
use persisted_evaluation_results::repository::evaluation_result_repository::PersistedPairResult;

#[test]
fn serializes_all_loaded_pairs_as_a_pair_runs_envelope() {
    let rows = vec![
        PersistedPairResult {
            id: 8,
            pair_name: "EUR/USD".to_owned(),
            result: serde_json::json!({"results":[{"signal":"buy"}]}),
        },
        PersistedPairResult {
            id: 9,
            pair_name: "GBP/USD".to_owned(),
            result: serde_json::json!({"order_history":[]}),
        },
    ];

    let output = serialize_persisted_evaluation_results(rows).expect("valid results");

    assert_eq!(output["pair_runs"].as_array().map(Vec::len), Some(2));
    assert_eq!(output["pair_runs"][0]["id"], 8);
    assert_eq!(output["pair_runs"][0]["pair_name"], "EUR/USD");
    assert_eq!(
        output["pair_runs"][0]["result"]["results"][0]["signal"],
        "buy"
    );
    assert_eq!(output["pair_runs"][1]["id"], 9);
}
