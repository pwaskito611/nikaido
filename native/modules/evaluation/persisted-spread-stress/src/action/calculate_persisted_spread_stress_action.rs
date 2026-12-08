use crate::kernel::config_input_parser::PersistedSpreadStressInput;
use crate::process::calculate_persisted_spread_stress::{
    SpreadStressError, calculate_persisted_spread_stress,
};
use serde_json::Value;

#[derive(Debug, PartialEq, Eq)]
pub struct ActionError {
    pub code: &'static str,
    pub message: &'static str,
    pub exit_code: u8,
}

pub fn calculate_persisted_spread_stress_action(
    input: &PersistedSpreadStressInput,
) -> Result<Value, ActionError> {
    if input.result_json.is_empty()
        || !input.addition_pips.is_finite()
        || input.addition_pips < 0.0
        || input.output_capacity_limit == 0
    {
        return Err(ActionError {
            code: "invalid_value",
            message: "The persisted spread stress request is invalid.",
            exit_code: 2,
        });
    }

    let result =
        calculate_persisted_spread_stress(&input.result_json, input.addition_pips, input.synthetic)
            .map_err(|error| match error {
                SpreadStressError::InvalidInput => ActionError {
                    code: "invalid_value",
                    message: "The persisted spread stress request is invalid.",
                    exit_code: 2,
                },
                SpreadStressError::InvalidResult => ActionError {
                    code: "invalid_value",
                    message: "The persisted evaluation result is invalid.",
                    exit_code: 2,
                },
                SpreadStressError::NoObservedSpread => ActionError {
                    code: "no_observed_spread",
                    message: "No observed spread is available for this evaluation result.",
                    exit_code: 2,
                },
                SpreadStressError::Overflow => ActionError {
                    code: "evaluation_overflow",
                    message: "The spread stress calculation exceeded numeric limits.",
                    exit_code: 2,
                },
            })?;

    let output_size = serde_json::to_vec(&result)
        .map_err(|_| ActionError {
            code: "serialization_failure",
            message: "The persisted spread stress result could not be encoded.",
            exit_code: 1,
        })?
        .len();

    if output_size >= input.output_capacity_limit {
        return Err(ActionError {
            code: "output_overflow",
            message: "The persisted spread stress result exceeds the configured output capacity.",
            exit_code: 2,
        });
    }

    Ok(result)
}
