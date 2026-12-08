#![allow(clippy::expect_used)]

use std::fs;
use std::process::{Command, Output};

fn run_service(file_name: &str, config: &str, cli_key: &str) -> Output {
    let path = std::env::temp_dir().join(format!(
        "nikaido-performance-metrics-{file_name}-{}.json",
        std::process::id()
    ));
    fs::write(&path, config).expect("write performance metrics config");
    let output = Command::new(env!("CARGO_BIN_EXE_performance-metrics"))
        .args(["--key", cli_key, "--config"])
        .arg(&path)
        .output()
        .expect("run performance metrics service");
    fs::remove_file(path).expect("remove performance metrics config");
    output
}

fn config(execution_key: &str, operation: &str) -> String {
    serde_json::json!({
        "schema_version": 1,
        "execution_key": execution_key,
        "operation": operation,
        "input": {
            "initial_capital": 100.0,
            "trades": [{
                "profit_loss": 10.0,
                "has_profit_loss": true,
                "is_closed": true,
                "portfolio_entry_rejected": false,
            }],
            "movements": [{
                "timestamp_micros": 1,
                "order_index": 0,
                "fill_index": 0,
                "capital_after": 90.0,
                "portfolio_entry_rejected": false,
            }],
        },
    })
    .to_string()
}

#[test]
fn emits_versioned_result_with_camel_case_metrics() {
    let output = run_service(
        "valid",
        &config("requested", "performance_metrics"),
        "requested",
    );
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse performance metrics response");

    assert_eq!(output.status.code(), Some(0));
    assert_eq!(response.get("schema_version"), Some(&serde_json::json!(1)));
    assert_eq!(
        response.get("execution_key"),
        Some(&serde_json::json!("requested"))
    );
    assert_eq!(
        response.get("status"),
        Some(&serde_json::json!("completed"))
    );
    assert_eq!(
        response
            .get("result")
            .and_then(|result| result.get("profitFactor")),
        Some(&serde_json::json!(null))
    );
    assert_eq!(
        response
            .get("result")
            .and_then(|result| result.get("maximumDrawdownPercent")),
        Some(&serde_json::json!(10.0))
    );
}

#[test]
fn rejects_an_operation_owned_by_another_service() {
    let output = run_service(
        "unsupported-operation",
        &config("requested", "session_evaluation_page"),
        "requested",
    );
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse failure response");

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        response.get("error").and_then(|error| error.get("code")),
        Some(&serde_json::json!("unsupported_operation"))
    );
}

#[test]
fn rejects_mismatched_execution_keys() {
    let output = run_service(
        "key-mismatch",
        &config("other", "performance_metrics"),
        "requested",
    );
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse failure response");

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        response.get("error").and_then(|error| error.get("code")),
        Some(&serde_json::json!("invalid_configuration"))
    );
}
