#![allow(clippy::expect_used, clippy::indexing_slicing)]

use std::fs;
use std::process::{Command, Output};

fn run_service(file_name: &str, config: &str, cli_key: &str) -> Output {
    let path = std::env::temp_dir().join(format!(
        "nikaido-monte-carlo-{file_name}-{}.json",
        std::process::id()
    ));
    fs::write(&path, config).expect("write Monte Carlo config");
    let output = Command::new(env!("CARGO_BIN_EXE_monte-carlo"))
        .args(["--key", cli_key, "--config"])
        .arg(&path)
        .output()
        .expect("run Monte Carlo service");
    fs::remove_file(path).expect("remove Monte Carlo config");
    output
}

fn config(execution_key: &str, operation: &str, simulation_count: u64) -> String {
    serde_json::json!({
        "schema_version": 1,
        "execution_key": execution_key,
        "operation": operation,
        "input": {
            "trades": [
                {"profit_loss": 10.0, "capital_at_open": null},
                {"profit_loss": -5.0, "capital_at_open": null},
            ],
            "simulation_count": simulation_count,
            "trades_per_simulation": 2,
            "method": 0,
            "risk_model": 0,
            "initial_capital": 100.0,
            "random_seed": 43,
        },
    })
    .to_string()
}

#[test]
fn runs_a_monte_carlo_request_through_the_json_cli_contract() {
    let output = run_service("valid", &config("requested", "monte_carlo", 8), "requested");
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse success response");

    assert_eq!(output.status.code(), Some(0));
    assert_eq!(response["status"], "completed");
    assert_eq!(
        response["result"]["equities"].as_array().map(Vec::len),
        Some(8)
    );
    assert_eq!(response["result"]["equities"][0], 105.0);
}

#[test]
fn rejects_zero_simulations_before_computing() {
    let output = run_service(
        "invalid-count",
        &config("requested", "monte_carlo", 0),
        "requested",
    );
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse failure response");

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(response["error"]["code"], "invalid_configuration");
}

#[test]
fn rejects_a_mismatched_execution_key() {
    let output = run_service(
        "key-mismatch",
        &config("other", "monte_carlo", 8),
        "requested",
    );
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse failure response");

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(response["error"]["code"], "invalid_configuration");
}

#[test]
fn rejects_operations_owned_by_another_service() {
    let output = run_service(
        "unsupported-operation",
        &config("requested", "performance_metrics", 8),
        "requested",
    );
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse failure response");

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(response["error"]["code"], "unsupported_operation");
}
