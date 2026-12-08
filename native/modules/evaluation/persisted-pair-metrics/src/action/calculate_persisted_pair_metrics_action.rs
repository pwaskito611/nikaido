use sqlx::mysql::{MySqlConnectOptions, MySqlPoolOptions};
use std::str::FromStr;

use crate::kernel::config_input_parser::{DatabaseConfig, PersistedPairMetricsInput};
use crate::process::calculate_persisted_pair_metrics::{
    PersistedPairMetricsError, calculate_persisted_pair_metrics,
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

pub fn validate_request(
    input: &PersistedPairMetricsInput,
    database: &DatabaseConfig,
) -> Result<(), ActionError> {
    if input.run_id == 0
        || input.pair_run_id == 0
        || database.host.is_empty()
        || database.username.is_empty()
        || database.database.is_empty()
        || database.port == 0
    {
        return Err(invalid_request());
    }

    Ok(())
}

pub async fn calculate_persisted_pair_metrics_action(
    input: &PersistedPairMetricsInput,
    database: &DatabaseConfig,
) -> Result<
    performance_metrics::process::calculate_performance_metrics::PerformanceMetrics,
    ActionError,
> {
    validate_request(input, database)?;

    let options = MySqlConnectOptions::from_str("mysql://localhost")
        .map_err(|_| invalid_database_configuration())?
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
    let result_json = repository
        .load(input.run_id, input.pair_run_id)
        .await
        .map_err(|error| match error {
            RepositoryError::InvalidRequest => invalid_request(),
            RepositoryError::NoEvaluationResults => no_evaluation_results(),
            RepositoryError::IncompleteResult => invalid_persisted_result(),
            RepositoryError::DatabaseFailure => database_failure(),
        })?;

    calculate_persisted_pair_metrics(&result_json).map_err(|error| match error {
        PersistedPairMetricsError::InvalidResult => invalid_persisted_result(),
        PersistedPairMetricsError::InvalidTrade => invalid_trade(),
        PersistedPairMetricsError::InvalidMetricsInput => invalid_metrics_input(),
        PersistedPairMetricsError::Overflow => numeric_overflow(),
    })
}

fn invalid_request() -> ActionError {
    ActionError {
        code: "invalid_configuration",
        message: "The persisted pair metrics request is invalid.",
        exit_code: 2,
    }
}

fn invalid_database_configuration() -> ActionError {
    ActionError {
        code: "invalid_configuration",
        message: "The database configuration is invalid.",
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

fn no_evaluation_results() -> ActionError {
    ActionError {
        code: "no_evaluation_results",
        message: "No successful pair result was found for the requested run.",
        exit_code: 2,
    }
}

fn invalid_persisted_result() -> ActionError {
    ActionError {
        code: "invalid_evaluation_metrics",
        message: "The persisted pair result is invalid.",
        exit_code: 2,
    }
}

fn invalid_trade() -> ActionError {
    ActionError {
        code: "invalid_evaluation_trade",
        message: "A persisted trade or movement contains an invalid value.",
        exit_code: 2,
    }
}

fn invalid_metrics_input() -> ActionError {
    ActionError {
        code: "invalid_evaluation_metrics",
        message: "The persisted pair metrics input is invalid.",
        exit_code: 2,
    }
}

fn numeric_overflow() -> ActionError {
    ActionError {
        code: "evaluation_overflow",
        message: "The persisted pair metrics calculation exceeded numeric limits.",
        exit_code: 2,
    }
}
