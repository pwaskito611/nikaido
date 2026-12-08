use sqlx::mysql::{MySqlConnectOptions, MySqlPoolOptions};
use std::str::FromStr;

use crate::kernel::config_input_parser::{DatabaseConfig, PersistedOverallEvaluationInput};
use crate::process::combine_persisted_overall_evaluation::{
    CombineOverallError, combine_persisted_overall_evaluation,
};
use crate::repository::evaluation_result_repository::{
    EvaluationResultRepository, RepositoryError,
};
use serde_json::Value;

#[derive(Debug, PartialEq, Eq)]
pub struct ActionError {
    pub code: &'static str,
    pub message: &'static str,
    pub exit_code: u8,
}

pub async fn combine_persisted_overall_evaluation_action(
    input: &PersistedOverallEvaluationInput,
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
    let persisted_results = repository
        .load(input.run_id, input.include_decisions)
        .await
        .map_err(map_repository_error)?;
    combine_persisted_overall_evaluation(
        &persisted_results,
        &input.configuration_json,
        &input.market_type_name,
        input.include_decisions,
    )
    .map_err(map_process_error)
}

fn validate_input(
    input: &PersistedOverallEvaluationInput,
    database: &DatabaseConfig,
) -> Result<(), ActionError> {
    if input.run_id == 0
        || input.configuration_json.is_empty()
        || input.market_type_name.is_empty()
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
        RepositoryError::WorkloadLimitExceeded => ActionError {
            code: "evaluation_workload_limit",
            message: "Persisted evaluation results exceed the configured size limit.",
            exit_code: 2,
        },
        RepositoryError::DatabaseFailure => database_failure(),
    }
}

fn map_process_error(error: CombineOverallError) -> ActionError {
    match error {
        CombineOverallError::InvalidConfiguration => invalid_configuration(),
        CombineOverallError::InvalidEvaluation => ActionError {
            code: "invalid_evaluation_metrics",
            message: "Persisted overall evaluation data is invalid.",
            exit_code: 2,
        },
        CombineOverallError::InvalidTrade => ActionError {
            code: "invalid_evaluation_trade",
            message: "A persisted portfolio trade contains an invalid value.",
            exit_code: 2,
        },
        CombineOverallError::Overflow => ActionError {
            code: "evaluation_overflow",
            message: "Overall evaluation exceeded numeric limits.",
            exit_code: 2,
        },
    }
}

fn invalid_configuration() -> ActionError {
    ActionError {
        code: "invalid_configuration",
        message: "The persisted overall evaluation request is invalid.",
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
