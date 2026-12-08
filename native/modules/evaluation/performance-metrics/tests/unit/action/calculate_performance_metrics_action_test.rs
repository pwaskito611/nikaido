use performance_metrics::action::calculate_performance_metrics_action::{
    ActionError, calculate_performance_metrics_action,
};
use performance_metrics::kernel::config_input_parser::PerformanceMetricsInput;

#[test]
fn action_returns_the_performance_metrics_for_a_valid_request() {
    let input = PerformanceMetricsInput {
        initial_capital: 100.0,
        trades: Vec::new(),
        movements: Vec::new(),
    };

    let result = calculate_performance_metrics_action(&input);

    assert!(matches!(result, Ok(metrics) if metrics.closed_trade_count == 0));
}

#[test]
fn action_reports_invalid_initial_capital() {
    let input = PerformanceMetricsInput {
        initial_capital: 0.0,
        trades: Vec::new(),
        movements: Vec::new(),
    };

    assert_eq!(
        calculate_performance_metrics_action(&input),
        Err(ActionError::InvalidInput)
    );
}
