use persisted_pair_metrics::process::calculate_persisted_pair_metrics::{
    PersistedPairMetricsError, calculate_persisted_pair_metrics,
};

const VALID_RESULT: &str = r#"{
    "initial_capital": 1000,
    "order_history": [
        {
            "close_date": "2026-10-12 10:01:00.000000",
            "profit_loss": 100,
            "portfolio_entry_rejected": false,
            "capital_after_close": 1100,
            "exit_fills": []
        },
        {
            "close_date": "2026-10-12 10:02:00.000000",
            "profit_loss": -55,
            "portfolio_entry_rejected": false,
            "capital_after_close": 1045,
            "exit_fills": [{
                "date": "2026-10-12T10:02:00.000000",
                "capital_after": 1045
            }]
        },
        {
            "close_date": "2026-10-12 10:03:00.000000",
            "profit_loss": -110,
            "portfolio_entry_rejected": false,
            "capital_after_close": 935,
            "exit_fills": [{
                "date": "2026-10-12 10:03:00.000000",
                "capital_after": 935
            }]
        },
        {
            "close_date": "2026-10-12 10:04:00.000000",
            "profit_loss": 55,
            "portfolio_entry_rejected": false,
            "capital_after_close": 990,
            "exit_fills": [{
                "date": "2026-10-12 10:04:00.000000",
                "capital_after": 990
            }]
        },
        {
            "close_date": "2026-10-12 10:05:00.000000",
            "profit_loss": 1000,
            "portfolio_entry_rejected": true,
            "capital_after_close": 100,
            "exit_fills": []
        }
    ]
}"#;

#[test]
fn calculates_metrics_from_one_persisted_pair_result() {
    let result = calculate_persisted_pair_metrics(VALID_RESULT);

    assert!(matches!(result, Ok(metrics)
        if metrics.has_profit_factor
            && metrics.closed_trade_count == 4
            && metrics.profit_factor == Some(155.0 / 165.0)
            && metrics.average_drawdown_percent == 10.0
            && metrics.maximum_drawdown_percent == 15.0
            && metrics.median_drawdown_percent == 10.0));
}

#[test]
fn rejects_missing_order_history_and_invalid_initial_capital() {
    assert_eq!(
        calculate_persisted_pair_metrics(r#"{"initial_capital":1000}"#),
        Err(PersistedPairMetricsError::InvalidResult)
    );
    assert_eq!(
        calculate_persisted_pair_metrics(r#"{"initial_capital":0,"order_history":[]}"#),
        Err(PersistedPairMetricsError::InvalidMetricsInput)
    );
}

#[test]
fn rejects_a_movement_with_an_invalid_timestamp() {
    let result = calculate_persisted_pair_metrics(
        r#"{"initial_capital":100,"order_history":[{"close_date":"invalid","capital_after_close":90}]}"#,
    );

    assert_eq!(result, Err(PersistedPairMetricsError::InvalidResult));
}

#[test]
fn skips_invalid_capital_values_in_exit_fills_before_reading_timestamps() {
    let result = calculate_persisted_pair_metrics(
        r#"{"initial_capital":100,"order_history":[{"close_date":"invalid","exit_fills":[{"date":"invalid","capital_after":"unknown"}]}]}"#,
    );

    assert!(matches!(result, Ok(metrics) if metrics.closed_trade_count == 0));
}
