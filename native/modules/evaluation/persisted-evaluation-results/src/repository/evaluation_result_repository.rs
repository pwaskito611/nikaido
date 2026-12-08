use persisted_backtest_results::repository::{
    RepositoryError as NormalizedRepositoryError, load_pair_results,
};
use sqlx::mysql::MySqlPool;

pub use persisted_backtest_results::repository::PersistedPairResult;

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

    pub async fn load(
        &self,
        run_id: u64,
        pair_run_id: u64,
    ) -> Result<Vec<PersistedPairResult>, RepositoryError> {
        load_pair_results(
            &self.pool,
            run_id,
            (pair_run_id != 0).then_some(pair_run_id),
            true,
            None,
        )
        .await
        .map_err(map_repository_error)
    }
}

fn map_repository_error(error: NormalizedRepositoryError) -> RepositoryError {
    match error {
        NormalizedRepositoryError::InvalidRequest => RepositoryError::InvalidRequest,
        NormalizedRepositoryError::NoEvaluationResults => RepositoryError::NoEvaluationResults,
        NormalizedRepositoryError::IncompleteResult => RepositoryError::IncompleteResult,
        NormalizedRepositoryError::WorkloadLimitExceeded => RepositoryError::IncompleteResult,
        NormalizedRepositoryError::DatabaseFailure => RepositoryError::DatabaseFailure,
    }
}
