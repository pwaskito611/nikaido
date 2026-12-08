use sqlx::mysql::{MySqlConnectOptions, MySqlPoolOptions};
use std::str::FromStr;

use persisted_overall_evaluation::repository::evaluation_result_repository::{
    EvaluationResultRepository as OverallEvaluationResultRepository,
    RepositoryError as OverallRepositoryError,
};
use serde_json::Value;

use crate::kernel::config_input_parser::{DatabaseConfig, PersistedEvaluationPageInput};
use crate::process::load_persisted_evaluation_page::{
    PersistedEvaluationPageError, build_persisted_evaluation_page,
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

pub async fn load_persisted_evaluation_page_action(
    input: &PersistedEvaluationPageInput,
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

    let persisted_results = if input.pair_run_id == 0 {
        OverallEvaluationResultRepository::new(pool.clone())
            .load(input.run_id, false)
            .await
            .map_err(map_overall_repository_error)?
    } else {
        EvaluationResultRepository::new(pool)
            .load_pair(input.run_id, input.pair_run_id)
            .await
            .map_err(map_repository_error)?
    };

    build_persisted_evaluation_page(&persisted_results, input).map_err(map_process_error)
}

fn validate_input(
    input: &PersistedEvaluationPageInput,
    database: &DatabaseConfig,
) -> Result<(), ActionError> {
    if input.run_id == 0
        || input.page == 0
        || input.page_size == 0
        || input.page_size > 50
        || input.cluster_count > 10
        || (input.cluster_count != 0
            && (input.selected_cluster == 0 || input.selected_cluster > input.cluster_count))
        || (input.pair_run_id == 0
            && (input.configuration_json.is_empty() || input.market_type_name.is_empty()))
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
        RepositoryError::NoEvaluationResults => no_evaluation_results(),
        RepositoryError::IncompleteResult => invalid_evaluation(),
        RepositoryError::DatabaseFailure => database_failure(),
    }
}

fn map_overall_repository_error(error: OverallRepositoryError) -> ActionError {
    match error {
        OverallRepositoryError::InvalidRequest => invalid_configuration(),
        OverallRepositoryError::NoEvaluationResults => no_evaluation_results(),
        OverallRepositoryError::IncompleteResult => invalid_evaluation(),
        OverallRepositoryError::WorkloadLimitExceeded => ActionError {
            code: "evaluation_workload_limit",
            message: "Persisted evaluation results exceed the configured size limit.",
            exit_code: 2,
        },
        OverallRepositoryError::DatabaseFailure => database_failure(),
    }
}

fn map_process_error(error: PersistedEvaluationPageError) -> ActionError {
    match error {
        PersistedEvaluationPageError::InvalidConfiguration => invalid_configuration(),
        PersistedEvaluationPageError::InvalidTrade => ActionError {
            code: "invalid_evaluation_trade",
            message: "A persisted portfolio trade contains an invalid value.",
            exit_code: 2,
        },
        PersistedEvaluationPageError::NumericOverflow => ActionError {
            code: "evaluation_overflow",
            message: "Overall evaluation exceeded numeric limits.",
            exit_code: 2,
        },
        PersistedEvaluationPageError::InvalidPageOptions => ActionError {
            code: "invalid_evaluation_page",
            message: "The persisted evaluation page options are invalid.",
            exit_code: 2,
        },
        PersistedEvaluationPageError::InvalidEvaluation => invalid_evaluation(),
    }
}

fn invalid_configuration() -> ActionError {
    ActionError {
        code: "invalid_configuration",
        message: "The persisted evaluation page request is invalid.",
        exit_code: 2,
    }
}

fn no_evaluation_results() -> ActionError {
    ActionError {
        code: "no_evaluation_results",
        message: "No successful pair results were found for the requested backtest.",
        exit_code: 2,
    }
}

fn invalid_evaluation() -> ActionError {
    ActionError {
        code: "invalid_evaluation_metrics",
        message: "Persisted evaluation data is invalid.",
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
