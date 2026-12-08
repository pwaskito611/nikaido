#![allow(clippy::expect_used)]

use run_backtest::domain::envelope_version::EnvelopeVersion;
use run_backtest::kernel::config_input_parser::{ParseConfigError, parse_config_input};

#[test]
fn parses_the_flat_laravel_request_envelope() {
    let envelope = parse_config_input(
        r#"{"schema_version":1,"execution_key":"bt_test","market_pair_id":9,"runtime":{"initial_capital":1000}}"#,
    )
    .expect("valid service request");

    assert_eq!(envelope.version, EnvelopeVersion::V1);
    assert_eq!(envelope.execution_key, "bt_test");
    assert_eq!(
        envelope.payload.get("market_pair_id"),
        Some(&serde_json::Value::from(9))
    );
    assert_eq!(
        envelope
            .payload
            .get("runtime")
            .and_then(|runtime| runtime.get("initial_capital")),
        Some(&serde_json::Value::from(1000))
    );
}

#[test]
fn rejects_unknown_schema_versions() {
    assert!(matches!(
        parse_config_input(r#"{"schema_version":2,"execution_key":"bt_test"}"#),
        Err(ParseConfigError::UnsupportedVersion)
    ));
}
