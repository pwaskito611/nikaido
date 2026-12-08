use sqlx::mysql::{MySqlConnectOptions, MySqlPoolOptions};
use std::str::FromStr;

use serde_json::Value;

use crate::kernel::config_input_parser::{DatabaseConfig, PersistedEvaluationResultsInput};
use crate::process::serialize_persisted_evaluation_results::{
    ProcessError, serialize_persisted_evaluation_results,
};
use crate::repository::evaluation_result_repository::{
    EvaluationResultRepository, RepositoryError,
};

#[derive(Debug, PartialEq, Eq)]
pub struct ActionError {
    pub code: &'static str,
    pub message: &'static str,
    pub exit_code: u8,
}

pub async fn load_persisted_evaluation_results_action(
    input: &PersistedEvaluationResultsInput,
    database: &DatabaseConfig,
) -> Result<Value, ActionError> {
    validate_input(input, database)?;
    let options = MySqlConnectOptions::from_str("mysql://localhost")
        .map_err(|_| invalid_configuration())?
        .host(&database.host)
        .port(database.port)
        .username(&database.username)
        .password(&database.password)
        .database(&database.database);
    let pool = MySqlPoolOptions::new()
        .max_connections(1)
        .connect_with(options)
        .await
        .map_err(|_| database_failure())?;
    let repository = EvaluationResultRepository::new(pool);
    let pair_results = repository
        .load(input.run_id, input.pair_run_id)
        .await
        .map_err(map_repository_error)?;

    serialize_persisted_evaluation_results(pair_results).map_err(map_process_error)
}

fn validate_input(
    input: &PersistedEvaluationResultsInput,
    database: &DatabaseConfig,
) -> Result<(), ActionError> {
    if input.run_id == 0
        || database.host.is_empty()
        || database.username.is_empty()
        || database.database.is_empty()
        || database.port == 0
    {
        return Err(invalid_configuration());
    }

    Ok(())
}

fn map_repository_error(error: RepositoryError) -> ActionError {
    match error {
        RepositoryError::InvalidRequest => invalid_configuration(),
        RepositoryError::NoEvaluationResults => ActionError {
            code: "no_evaluation_results",
            message: "No successful pair results were found for the requested backtest.",
            exit_code: 2,
        },
        RepositoryError::IncompleteResult => ActionError {
            code: "invalid_evaluation_metrics",
            message: "A successful persisted pair result is incomplete.",
            exit_code: 2,
        },
        RepositoryError::DatabaseFailure => database_failure(),
    }
}

fn map_process_error(error: ProcessError) -> ActionError {
    match error {
        ProcessError::InvalidEvaluation => ActionError {
            code: "invalid_evaluation_metrics",
            message: "Persisted evaluation data is invalid.",
            exit_code: 2,
        },
    }
}

fn invalid_configuration() -> ActionError {
    ActionError {
        code: "invalid_configuration",
        message: "The persisted evaluation results request is invalid.",
        exit_code: 2,
    }
}

fn database_failure() -> ActionError {
    ActionError {
        code: "database_failure",
        message: "The persisted evaluation database could not be queried.",
        exit_code: 1,
    }
}
