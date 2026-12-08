#![allow(clippy::expect_used)]

use std::fs;
use std::process::Command;

#[test]
fn mismatched_execution_key_returns_the_versioned_error_envelope() {
    let path = std::env::temp_dir().join(format!(
        "nikaido-backtest-config-{}.json",
        std::process::id()
    ));
    fs::write(
        &path,
        r#"{"schema_version":1,"execution_key":"different","market_pair_id":1}"#,
    )
    .expect("write fixture config");
    let output = Command::new(env!("CARGO_BIN_EXE_backtest-database"))
        .args(["--key", "requested", "--config"])
        .arg(&path)
        .output()
        .expect("run backtest service");
    let cleanup = fs::remove_file(&path);
    assert!(cleanup.is_ok(), "remove fixture config");

    assert_eq!(output.status.code(), Some(2));
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse CLI response");
    assert_eq!(response.get("schema_version"), Some(&serde_json::json!(1)));
    assert_eq!(
        response.get("execution_key"),
        Some(&serde_json::json!("requested"))
    );
    assert_eq!(response.get("status"), Some(&serde_json::json!("failed")));
    assert_eq!(
        response.get("error").and_then(|error| error.get("code")),
        Some(&serde_json::json!("invalid_configuration"))
    );
}
