use persisted_overall_evaluation::process::combine_persisted_overall_evaluation::{
    CombineOverallError, combine_persisted_overall_evaluation,
};
use serde_json::Value;
use session_evaluation_page::process::persisted_evaluation_page::{
    PageError, PageOptions, build_session_evaluation_page,
};

use crate::kernel::config_input_parser::PersistedEvaluationPageInput;

#[derive(Debug, PartialEq, Eq)]
pub enum PersistedEvaluationPageError {
    InvalidConfiguration,
    InvalidEvaluation,
    InvalidTrade,
    NumericOverflow,
    InvalidPageOptions,
}

pub fn build_persisted_evaluation_page(
    persisted_results_json: &str,
    input: &PersistedEvaluationPageInput,
) -> Result<Value, PersistedEvaluationPageError> {
    let (evaluation_json, persisted_analysis_result) = if input.pair_run_id == 0 {
        let combined = combine_persisted_overall_evaluation(
            persisted_results_json,
            &input.configuration_json,
            &input.market_type_name,
            false,
        )
        .map_err(map_combine_error)?;
        (
            serde_json::to_string(&combined)
                .map_err(|_| PersistedEvaluationPageError::InvalidEvaluation)?,
            None,
        )
    } else {
        let evaluation: Value = serde_json::from_str(persisted_results_json)
            .map_err(|_| PersistedEvaluationPageError::InvalidEvaluation)?;
        let pair_runs = evaluation
            .get("pair_runs")
            .and_then(Value::as_array)
            .filter(|pair_runs| pair_runs.len() == 1)
            .ok_or(PersistedEvaluationPageError::InvalidEvaluation)?;
        let result = pair_runs
            .first()
            .and_then(|pair_run| pair_run.get("result"))
            .filter(|result| result.is_object())
            .cloned()
            .ok_or(PersistedEvaluationPageError::InvalidEvaluation)?;
        (persisted_results_json.to_owned(), Some(result))
    };
    let page = build_session_evaluation_page(
        &evaluation_json,
        PageOptions {
            page: input.page,
            page_size: input.page_size,
            cluster_count: input.cluster_count,
            selected_cluster: input.selected_cluster,
        },
    )
    .map_err(map_page_error)?;
    let mut page: Value =
        serde_json::from_str(&page).map_err(|_| PersistedEvaluationPageError::InvalidEvaluation)?;
    if let Some(result) = persisted_analysis_result {
        page.as_object_mut()
            .ok_or(PersistedEvaluationPageError::InvalidEvaluation)?
            .insert("persisted_analysis_result".to_owned(), result);
    }

    Ok(page)
}

fn map_combine_error(error: CombineOverallError) -> PersistedEvaluationPageError {
    match error {
        CombineOverallError::InvalidConfiguration => {
            PersistedEvaluationPageError::InvalidConfiguration
        }
        CombineOverallError::InvalidEvaluation => PersistedEvaluationPageError::InvalidEvaluation,
        CombineOverallError::InvalidTrade => PersistedEvaluationPageError::InvalidTrade,
        CombineOverallError::Overflow => PersistedEvaluationPageError::NumericOverflow,
    }
}

fn map_page_error(error: PageError) -> PersistedEvaluationPageError {
    match error {
        PageError::InvalidOptions => PersistedEvaluationPageError::InvalidPageOptions,
        PageError::InvalidJson | PageError::InvalidEvaluation | PageError::Serialization => {
            PersistedEvaluationPageError::InvalidEvaluation
        }
    }
}
