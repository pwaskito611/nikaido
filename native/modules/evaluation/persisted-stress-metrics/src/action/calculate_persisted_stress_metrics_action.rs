use crate::kernel::config_input_parser::PersistedStressMetricsInput;
use crate::process::calculate_fluctuation_stress_metrics::{
    StressMetricsError, calculate_fluctuation_stress_metrics,
};
use serde::Serialize;

#[derive(Debug, PartialEq, Eq)]
pub struct ActionError {
    pub code: &'static str,
    pub message: String,
    pub exit_code: u8,
}

#[derive(Debug, Serialize)]
pub struct PersistedStressMetrics {
    pub baseline: crate::process::calculate_fluctuation_stress_metrics::StressMetrics,
    pub scenario: crate::process::calculate_fluctuation_stress_metrics::StressMetrics,
}

pub fn calculate_persisted_stress_metrics_action(
    input: &PersistedStressMetricsInput,
) -> Result<PersistedStressMetrics, ActionError> {
    if input.result_json.is_empty()
        || !input.stress_parameter.is_finite()
        || input.stress_parameter < 0.0
    {
        return Err(ActionError {
            code: "invalid_value",
            message: "The persisted stress metrics request is invalid.".to_owned(),
            exit_code: 2,
        });
    }

    let metrics = calculate_fluctuation_stress_metrics(&input.result_json, input.stress_parameter)
        .map_err(|error| match error {
            StressMetricsError::InvalidInput => ActionError {
                code: "invalid_value",
                message: "The persisted stress metrics request is invalid.".to_owned(),
                exit_code: 2,
            },
            StressMetricsError::InvalidValue(path) => ActionError {
                code: "invalid_value",
                message: format!(
                    "The persisted evaluation result contains an invalid value at {path}."
                ),
                exit_code: 2,
            },
            StressMetricsError::Overflow => ActionError {
                code: "evaluation_overflow",
                message: "The stress metrics calculation exceeded numeric limits.".to_owned(),
                exit_code: 2,
            },
        })?;

    Ok(PersistedStressMetrics {
        baseline: metrics.baseline,
        scenario: metrics.scenario,
    })
}
