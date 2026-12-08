use persisted_backtest_results::repository::{
    RepositoryError as NormalizedRepositoryError, load_pair_results,
};
use serde_json::json;
use sqlx::mysql::MySqlPool;

pub struct EvaluationResultRepository {
    pool: MySqlPool,
}

#[derive(Debug, PartialEq, Eq)]
pub enum RepositoryError {
    InvalidRequest,
    NoEvaluationResults,
    IncompleteResult,
    DatabaseFailure,
}

impl EvaluationResultRepository {
    pub fn new(pool: MySqlPool) -> Self {
        Self { pool }
    }

    pub async fn load_pair(
        &self,
        run_id: u64,
        pair_run_id: u64,
    ) -> Result<String, RepositoryError> {
        let pair_results = load_pair_results(&self.pool, run_id, Some(pair_run_id), true, None)
            .await
            .map_err(map_repository_error)?;
        let pair_result = pair_results
            .first()
            .filter(|result| result.id == pair_run_id)
            .ok_or(RepositoryError::IncompleteResult)?;

        serde_json::to_string(&json!({
            "pair_runs": [{
                "id": pair_result.id,
                "pair_name": pair_result.pair_name,
                "result": pair_result.result,
            }]
        }))
        .map_err(|_| RepositoryError::IncompleteResult)
    }
}

fn map_repository_error(error: NormalizedRepositoryError) -> RepositoryError {
    match error {
        NormalizedRepositoryError::InvalidRequest => RepositoryError::InvalidRequest,
        NormalizedRepositoryError::NoEvaluationResults => RepositoryError::NoEvaluationResults,
        NormalizedRepositoryError::IncompleteResult
        | NormalizedRepositoryError::WorkloadLimitExceeded => RepositoryError::IncompleteResult,
        NormalizedRepositoryError::DatabaseFailure => RepositoryError::DatabaseFailure,
    }
}
