use serde_json::{Value, json};

use crate::repository::evaluation_result_repository::PersistedPairResult;

#[derive(Debug, PartialEq, Eq)]
pub enum ProcessError {
    InvalidEvaluation,
}

pub fn serialize_persisted_evaluation_results(
    pair_results: Vec<PersistedPairResult>,
) -> Result<Value, ProcessError> {
    let pair_runs = pair_results
        .into_iter()
        .map(serialize_pair_result)
        .collect::<Result<Vec<_>, _>>()?;

    Ok(json!({ "pair_runs": pair_runs }))
}

fn serialize_pair_result(pair_result: PersistedPairResult) -> Result<Value, ProcessError> {
    if !pair_result.result.is_object() {
        return Err(ProcessError::InvalidEvaluation);
    }

    Ok(json!({
        "id": pair_result.id,
        "pair_name": pair_result.pair_name,
        "result": pair_result.result,
    }))
}
