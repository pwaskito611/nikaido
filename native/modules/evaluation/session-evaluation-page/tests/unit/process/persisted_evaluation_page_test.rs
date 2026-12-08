#![allow(clippy::expect_used)]

use session_evaluation_page::process::persisted_evaluation_page::{
    PageError, PageOptions, build_session_evaluation_page,
};

fn options() -> PageOptions {
    PageOptions {
        page: 1,
        page_size: 10,
        cluster_count: 0,
        selected_cluster: 1,
    }
}

#[test]
fn reports_invalid_json() {
    assert_eq!(
        build_session_evaluation_page("not-json", options()),
        Err(PageError::InvalidJson)
    );
}

#[test]
fn requires_order_and_decision_arrays() {
    assert_eq!(
        build_session_evaluation_page(r#"{"initial_capital":1000}"#, options()),
        Err(PageError::InvalidEvaluation)
    );
}

#[test]
fn rejects_invalid_page_options() {
    let invalid_options = PageOptions {
        page_size: 51,
        ..options()
    };

    assert_eq!(
        build_session_evaluation_page(
            r#"{"initial_capital":1000,"results":[],"order_history":[]}"#,
            invalid_options
        ),
        Err(PageError::InvalidOptions)
    );
}

#[test]
fn excludes_none_decisions_from_pages_without_changing_candle_count() {
    let result = build_session_evaluation_page(
        r#"{
            "initial_capital":1000,
            "evaluated_candle_count":2,
            "results":[
                {"candle":{"price_date":"2026-01-01 01:00:00"},"signal":"none"},
                {"candle":{"price_date":"2026-01-01 02:00:00"},"signal":"long"}
            ],
            "order_history":[]
        }"#,
        options(),
    )
    .expect("evaluation page is built")
    .parse::<serde_json::Value>()
    .expect("evaluation page is valid JSON");

    assert_eq!(
        result
            .get("decisions")
            .and_then(|decisions| decisions.get("total")),
        Some(&serde_json::json!(1))
    );
    assert_eq!(
        result
            .get("decisions")
            .and_then(|decisions| decisions.get("data"))
            .and_then(serde_json::Value::as_array)
            .and_then(|decisions| decisions.first())
            .and_then(|decision| decision.get("signal")),
        Some(&serde_json::json!("long"))
    );
    assert_eq!(
        result.get("evaluated_candle_count"),
        Some(&serde_json::json!(2))
    );
}
