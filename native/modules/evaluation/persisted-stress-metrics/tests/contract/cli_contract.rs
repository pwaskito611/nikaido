#![allow(clippy::expect_used)]

use std::fs;
use std::process::{Command, Output};

fn run_service(file_name: &str, config: &str, cli_key: &str) -> Output {
    let path = std::env::temp_dir().join(format!(
        "nikaido-persisted-stress-metrics-{file_name}-{}.json",
        std::process::id()
    ));
    fs::write(&path, config).expect("write persisted stress metrics config");
    let output = Command::new(env!("CARGO_BIN_EXE_persisted-stress-metrics"))
        .args(["--key", cli_key, "--config"])
        .arg(&path)
        .output()
        .expect("run persisted stress metrics service");
    fs::remove_file(path).expect("remove persisted stress metrics config");
    output
}

fn config(execution_key: &str, operation: &str) -> String {
    serde_json::json!({
        "schema_version": 1,
        "execution_key": execution_key,
        "operation": operation,
        "input": {
            "result_json": r#"{"initial_capital":1000,"order_history":[]}"#,
            "stress_parameter": 0.0,
        },
    })
    .to_string()
}

fn config_with_result(execution_key: &str, result_json: &str) -> String {
    serde_json::json!({
        "schema_version": 1,
        "execution_key": execution_key,
        "operation": "persisted_stress",
        "input": {
            "result_json": result_json,
            "stress_parameter": 0.0,
        },
    })
    .to_string()
}

#[test]
fn emits_the_json_cli_contract_for_valid_input() {
    let output = run_service(
        "success",
        &config("requested", "persisted_stress"),
        "requested",
    );
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse success response");

    assert_eq!(output.status.code(), Some(0));
    assert_eq!(
        response.get("status").and_then(serde_json::Value::as_str),
        Some("completed")
    );
    let metric_values = response
        .get("result")
        .and_then(|result| result.get("baseline"))
        .and_then(|baseline| baseline.get("values"))
        .and_then(serde_json::Value::as_array);
    assert_eq!(metric_values.map(Vec::len), Some(25));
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
    assert_eq!(
        response
            .get("error")
            .and_then(|error| error.get("code"))
            .and_then(serde_json::Value::as_str),
        Some("unsupported_operation")
    );
}

#[test]
fn includes_the_invalid_field_path_in_the_error_response() {
    let result_json = r#"{"initial_capital":1000,"order_history":[{"signal":"long","entry_price":"invalid","position_size":1,"pnl_multiplier":1}]}"#;
    let output = run_service(
        "invalid-result",
        &config_with_result("requested", result_json),
        "requested",
    );
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse failure response");

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        response
            .get("error")
            .and_then(|error| error.get("message"))
            .and_then(serde_json::Value::as_str),
        Some(
            "The persisted evaluation result contains an invalid value at order_history[0].entry_price."
        )
    );
}
