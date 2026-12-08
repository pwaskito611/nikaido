use persisted_overall_evaluation::repository::evaluation_result_repository::{
    EvaluationResultRepository, RepositoryError,
};
use serde_json::{Value, json};
use sqlx::mysql::{MySqlConnectOptions, MySqlPoolOptions};
use std::str::FromStr;

use crate::action::run_monte_carlo_action::{ActionError, run_monte_carlo_action};
use crate::kernel::config_input_parser::{DatabaseConfig, PersistedOverallMonteCarloInput};
use crate::process::persisted_monte_carlo::{
    MonteCarloSettings, PersistedMonteCarloError, prepare_persisted_overall_monte_carlo,
};

pub async fn run_persisted_overall_monte_carlo_action(
    input: &PersistedOverallMonteCarloInput,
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
    let persisted_results = EvaluationResultRepository::new(pool)
        .load(input.run_id, false)
        .await
        .map_err(map_repository_error)?;
    let settings = MonteCarloSettings::from(input);
    let prepared = prepare_persisted_overall_monte_carlo(
        &persisted_results,
        &input.configuration_json,
        &input.market_type_name,
        &settings,
    )
    .map_err(map_process_error)?;
    let mut result = run_monte_carlo_action(&prepared.input)?;
    let result_object = result.as_object_mut().ok_or_else(internal_error)?;
    result_object.insert(
        "tradesPerSimulation".to_owned(),
        json!(prepared.trades_per_simulation),
    );

    Ok(result)
}

fn validate_input(
    input: &PersistedOverallMonteCarloInput,
    database: &DatabaseConfig,
) -> Result<(), ActionError> {
    if input.run_id == 0
        || input.pair_run_id != 0
        || input.simulation_count == 0
        || !input.initial_capital.is_finite()
        || input.initial_capital <= 0.0
        || !input.drawdown_threshold_percent.is_finite()
        || !(0.0..=100.0).contains(&input.drawdown_threshold_percent)
        || !matches!(input.method, 0 | 1)
        || !matches!(input.risk_model, 0 | 1)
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
        RepositoryError::IncompleteResult => invalid_evaluation(),
        RepositoryError::WorkloadLimitExceeded => ActionError {
            code: "evaluation_workload_limit",
            message: "Persisted overall evaluation results exceed the configured size limit.",
            exit_code: 2,
        },
        RepositoryError::DatabaseFailure => database_failure(),
    }
}

fn map_process_error(error: PersistedMonteCarloError) -> ActionError {
    match error {
        PersistedMonteCarloError::InvalidConfiguration => invalid_configuration(),
        PersistedMonteCarloError::InvalidEvaluation => invalid_evaluation(),
        PersistedMonteCarloError::InvalidTrade => ActionError {
            code: "invalid_evaluation_trade",
            message: "A persisted overall Monte Carlo trade contains an invalid value.",
            exit_code: 2,
        },
        PersistedMonteCarloError::NumericOverflow => ActionError {
            code: "evaluation_overflow",
            message: "Persisted overall Monte Carlo exceeded numeric limits.",
            exit_code: 2,
        },
        PersistedMonteCarloError::NoClosedTrades => ActionError {
            code: "no_closed_trades",
            message: "Monte Carlo requires at least one closed trade with a numeric P/L.",
            exit_code: 2,
        },
        PersistedMonteCarloError::WorkloadLimit => ActionError {
            code: "evaluation_workload_limit",
            message: "Monte Carlo simulations exceed available memory limits.",
            exit_code: 2,
        },
    }
}

fn invalid_configuration() -> ActionError {
    ActionError {
        code: "invalid_configuration",
        message: "The persisted overall Monte Carlo request is invalid.",
        exit_code: 2,
    }
}

fn invalid_evaluation() -> ActionError {
    ActionError {
        code: "invalid_evaluation_metrics",
        message: "Persisted overall evaluation data is invalid.",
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

fn internal_error() -> ActionError {
    ActionError {
        code: "internal_error",
        message: "The persisted overall Monte Carlo result could not be serialized.",
        exit_code: 1,
    }
}
