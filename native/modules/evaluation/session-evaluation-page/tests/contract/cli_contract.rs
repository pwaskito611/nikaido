#![allow(clippy::expect_used)]

use std::fs;
use std::process::{Command, Output};

fn run_service(file_name: &str, config: &str, cli_key: &str) -> Output {
    let path = std::env::temp_dir().join(format!(
        "nikaido-evaluation-{file_name}-{}.json",
        std::process::id()
    ));
    fs::write(&path, config).expect("write evaluation config");
    let output = Command::new(env!("CARGO_BIN_EXE_session-evaluation-page"))
        .args(["--key", cli_key, "--config"])
        .arg(&path)
        .output()
        .expect("run evaluation service");
    fs::remove_file(path).expect("remove evaluation config");
    output
}

fn config(execution_key: &str) -> String {
    serde_json::json!({
        "schema_version": 1,
        "execution_key": execution_key,
        "operation": "session_evaluation_page",
        "input": {
            "result_json": r#"{"initial_capital":1000,"results":[],"order_history":[]}"#,
            "page": 1,
            "page_size": 10,
            "cluster_count": 0,
            "selected_cluster": 1,
        },
    })
    .to_string()
}

#[test]
fn emits_the_versioned_result_envelope_for_a_valid_request() {
    let output = run_service("valid", &config("requested"), "requested");
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse evaluation response");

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
            .and_then(|result| result.get("order_count")),
        Some(&serde_json::json!(0))
    );
}

#[test]
fn rejects_a_mismatched_execution_key() {
    let output = run_service("key-mismatch", &config("other"), "requested");
    let response: serde_json::Value =
        serde_json::from_slice(&output.stdout).expect("parse evaluation response");

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        response.get("error").and_then(|error| error.get("code")),
        Some(&serde_json::json!("invalid_configuration"))
    );
}
