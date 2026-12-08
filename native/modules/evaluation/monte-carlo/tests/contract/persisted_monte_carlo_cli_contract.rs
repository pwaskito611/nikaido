#![allow(clippy::expect_used)]

use std::fs;
use std::process::{Command, Output};

fn run_service(file_name: &str, config: &str) -> Output {
    let path = std::env::temp_dir().join(format!(
        "nikaido-persisted-monte-carlo-{file_name}-{}.json",
        std::process::id()
    ));
    fs::write(&path, config).expect("write persisted Monte Carlo config");
    let output = Command::new(env!("CARGO_BIN_EXE_monte-carlo"))
        .args(["--key", "requested", "--config"])
        .arg(&path)
        .output()
        .expect("run persisted Monte Carlo service");
    fs::remove_file(path).expect("remove persisted Monte Carlo config");
    output
}

#[test]
fn rejects_invalid_persisted_identifiers_before_connecting_to_mysql() {
    let config = serde_json::json!({
        "schema_version": 1,
        "execution_key": "requested",
        "operation": "persisted_pair_monte_carlo",
        "input": {
            "run_id": 0,
            "pair_run_id": 2,
            "simulation_count": 1,
            "trades_per_simulation": 0,
            "method": 1,
            "risk_model": 0,
            "initial_capital": 100.0,
            "drawdown_threshold_percent": 20.0,
            "random_seed": 7,
        },
        "database": {
            "host": "127.0.0.1",
            "username": "test",
            "password": "",
            "database": "test",
            "port": 3306,
        }
    })
    .to_string();
    let output = run_service("invalid-identifiers", &config);
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse failure response");

    assert_eq!(output.status.code(), Some(2));
    let error_code = response
        .get("error")
        .and_then(|error| error.get("code"))
        .and_then(serde_json::Value::as_str);
    assert_eq!(error_code, Some("invalid_configuration"));
}

#[test]
fn rejects_invalid_overall_identifiers_before_connecting_to_mysql() {
    let config = serde_json::json!({
        "schema_version": 1,
        "execution_key": "requested",
        "operation": "persisted_overall_monte_carlo",
        "input": {
            "run_id": 0,
            "pair_run_id": 0,
            "simulation_count": 1,
            "trades_per_simulation": 0,
            "method": 1,
            "risk_model": 0,
            "initial_capital": 100.0,
            "drawdown_threshold_percent": 20.0,
            "random_seed": 7,
            "configuration_json": "{\"capital_mode\":\"shared\"}",
            "market_type_name": "Forex",
        },
        "database": {
            "host": "127.0.0.1",
            "username": "test",
            "password": "",
            "database": "test",
            "port": 3306,
        }
    })
    .to_string();
    let output = run_service("invalid-overall-identifiers", &config);
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse failure response");

    assert_eq!(output.status.code(), Some(2));
    let error_code = response
        .get("error")
        .and_then(|error| error.get("code"))
        .and_then(serde_json::Value::as_str);
    assert_eq!(error_code, Some("invalid_configuration"));
}
