use crate::kernel::config_input_parser::PerformanceMetricsInput;
use crate::process::calculate_performance_metrics::{MetricsError, calculate_performance_metrics};

#[derive(Debug, PartialEq, Eq)]
pub enum ActionError {
    InvalidInput,
    InvalidTrade,
    Overflow,
}

pub fn calculate_performance_metrics_action(
    input: &PerformanceMetricsInput,
) -> Result<crate::process::calculate_performance_metrics::PerformanceMetrics, ActionError> {
    calculate_performance_metrics(input).map_err(|error| match error {
        MetricsError::InvalidInput => ActionError::InvalidInput,
        MetricsError::InvalidTrade => ActionError::InvalidTrade,
        MetricsError::Overflow => ActionError::Overflow,
    })
}
