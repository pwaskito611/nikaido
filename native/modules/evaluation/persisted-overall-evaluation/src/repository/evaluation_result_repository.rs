use persisted_backtest_results::repository::{
    RepositoryError as NormalizedRepositoryError, load_pair_results,
};
use serde_json::json;
use sqlx::mysql::MySqlPool;

const MAXIMUM_JSON_BYTES: usize = 16 * 1024 * 1024;

pub struct EvaluationResultRepository {
    pool: MySqlPool,
}

#[derive(Debug, PartialEq, Eq)]
pub enum RepositoryError {
    InvalidRequest,
    NoEvaluationResults,
    IncompleteResult,
    WorkloadLimitExceeded,
    DatabaseFailure,
}

impl EvaluationResultRepository {
    pub fn new(pool: MySqlPool) -> Self {
        Self { pool }
    }

    pub async fn load(
        &self,
        run_id: u64,
        include_decisions: bool,
    ) -> Result<String, RepositoryError> {
        let pair_results = load_pair_results(
            &self.pool,
            run_id,
            None,
            include_decisions,
            Some(MAXIMUM_JSON_BYTES),
        )
        .await
        .map_err(map_repository_error)?;
        let pair_runs = pair_results
            .into_iter()
            .map(|pair_result| {
                json!({
                    "id": pair_result.id,
                    "pair_name": pair_result.pair_name,
                    "result": pair_result.result,
                })
            })
            .collect::<Vec<_>>();
        let output = serde_json::to_string(&json!({"pair_runs": pair_runs}))
            .map_err(|_| RepositoryError::IncompleteResult)?;
        if output.len() > MAXIMUM_JSON_BYTES {
            return Err(RepositoryError::WorkloadLimitExceeded);
        }

        Ok(output)
    }
}

fn map_repository_error(error: NormalizedRepositoryError) -> RepositoryError {
    match error {
        NormalizedRepositoryError::InvalidRequest => RepositoryError::InvalidRequest,
        NormalizedRepositoryError::NoEvaluationResults => RepositoryError::NoEvaluationResults,
        NormalizedRepositoryError::IncompleteResult => RepositoryError::IncompleteResult,
        NormalizedRepositoryError::WorkloadLimitExceeded => RepositoryError::WorkloadLimitExceeded,
        NormalizedRepositoryError::DatabaseFailure => RepositoryError::DatabaseFailure,
    }
}
