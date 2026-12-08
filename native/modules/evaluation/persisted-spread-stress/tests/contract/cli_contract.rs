#![allow(clippy::expect_used, clippy::indexing_slicing)]

use std::fs;
use std::process::{Command, Output};

fn run_service(file_name: &str, config: &str, cli_key: &str) -> Output {
    let path = std::env::temp_dir().join(format!(
        "nikaido-persisted-spread-stress-{file_name}-{}.json",
        std::process::id()
    ));
    fs::write(&path, config).expect("write persisted spread stress config");
    let output = Command::new(env!("CARGO_BIN_EXE_persisted-spread-stress"))
        .args(["--key", cli_key, "--config"])
        .arg(&path)
        .output()
        .expect("run persisted spread stress service");
    fs::remove_file(path).expect("remove persisted spread stress config");
    output
}

fn config(execution_key: &str, operation: &str) -> String {
    serde_json::json!({
        "schema_version": 1,
        "execution_key": execution_key,
        "operation": operation,
        "input": {
            "result_json": "{\"result\":{\"pair\":\"EUR/USD\",\"results\":[],\"order_history\":[]}}",
            "addition_pips": 1.0,
            "synthetic": true,
            "output_capacity_limit": 4096,
        },
    })
    .to_string()
}

#[test]
fn emits_the_json_cli_contract_for_valid_synthetic_input() {
    let output = run_service(
        "success",
        &config("requested", "persisted_spread_stress"),
        "requested",
    );
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse success response");

    assert_eq!(output.status.code(), Some(0));
    assert_eq!(response["status"], "completed");
    assert_eq!(response["result"]["synthetic"], true);
}

#[test]
fn rejects_an_operation_owned_by_another_service() {
    let output = run_service(
        "wrong-operation",
        &config("requested", "performance_metrics"),
        "requested",
    );
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse failure response");

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(response["error"]["code"], "unsupported_operation");
}
