#![allow(clippy::expect_used)]

use std::fs;
use std::process::{Command, Output};

fn run_service(file_name: &str, config: &str, cli_key: &str) -> Output {
    let path = std::env::temp_dir().join(format!(
        "nikaido-persisted-pair-metrics-{file_name}-{}.json",
        std::process::id()
    ));
    fs::write(&path, config).expect("write persisted pair metrics config");
    let output = Command::new(env!("CARGO_BIN_EXE_persisted-pair-metrics"))
        .args(["--key", cli_key, "--config"])
        .arg(&path)
        .output()
        .expect("run persisted pair metrics service");
    fs::remove_file(path).expect("remove persisted pair metrics config");
    output
}

fn config(execution_key: &str, operation: &str, run_id: u64) -> String {
    serde_json::json!({
        "schema_version": 1,
        "execution_key": execution_key,
        "operation": operation,
        "database": {
            "host": "127.0.0.1",
            "username": "nikaido-test",
            "password": "invalid",
            "database": "nikaido-test",
            "port": 1,
        },
        "input": {
            "run_id": run_id,
            "pair_run_id": 9,
        },
    })
    .to_string()
}

#[test]
fn rejects_zero_run_id_without_attempting_a_database_connection() {
    let output = run_service(
        "invalid-run",
        &config("requested", "persisted_pair_metrics", 0),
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

#[test]
fn rejects_a_mismatched_execution_key_before_database_access() {
    let output = run_service(
        "key-mismatch",
        &config("other", "persisted_pair_metrics", 7),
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

#[test]
fn rejects_operations_owned_by_another_service() {
    let output = run_service(
        "unsupported-operation",
        &config("requested", "performance_metrics", 7),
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
