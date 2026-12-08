use persisted_overall_evaluation::process::combine_persisted_overall_evaluation::{
    CombineOverallError, combine_persisted_overall_evaluation,
};
use serde_json::Value;

use crate::kernel::config_input_parser::{
    MonteCarloInput, MonteCarloTradeInput, PersistedMonteCarloInput,
    PersistedOverallMonteCarloInput,
};

#[derive(Debug, PartialEq, Eq)]
pub enum PersistedMonteCarloError {
    InvalidConfiguration,
    InvalidEvaluation,
    InvalidTrade,
    NumericOverflow,
    NoClosedTrades,
    WorkloadLimit,
}

#[derive(Clone, Copy, Debug)]
pub struct MonteCarloSettings {
    pub simulation_count: u64,
    pub trades_per_simulation: u64,
    pub method: i32,
    pub risk_model: i32,
    pub initial_capital: f64,
    pub random_seed: u32,
}

impl From<&PersistedMonteCarloInput> for MonteCarloSettings {
    fn from(input: &PersistedMonteCarloInput) -> Self {
        Self {
            simulation_count: input.simulation_count,
            trades_per_simulation: input.trades_per_simulation,
            method: input.method,
            risk_model: input.risk_model,
            initial_capital: input.initial_capital,
            random_seed: input.random_seed,
        }
    }
}

impl From<&PersistedOverallMonteCarloInput> for MonteCarloSettings {
    fn from(input: &PersistedOverallMonteCarloInput) -> Self {
        Self {
            simulation_count: input.simulation_count,
            trades_per_simulation: input.trades_per_simulation,
            method: input.method,
            risk_model: input.risk_model,
            initial_capital: input.initial_capital,
            random_seed: input.random_seed,
        }
    }
}

#[derive(Debug)]
pub struct PreparedPersistedMonteCarlo {
    pub input: MonteCarloInput,
    pub trades_per_simulation: u64,
}

pub fn prepare_persisted_monte_carlo(
    result_json: &str,
    settings: &MonteCarloSettings,
) -> Result<PreparedPersistedMonteCarlo, PersistedMonteCarloError> {
    let result: Value = serde_json::from_str(result_json)
        .map_err(|_| PersistedMonteCarloError::InvalidEvaluation)?;
    prepare_persisted_monte_carlo_result(&result, settings)
}

pub fn prepare_persisted_overall_monte_carlo(
    persisted_results_json: &str,
    configuration_json: &str,
    market_type_name: &str,
    settings: &MonteCarloSettings,
) -> Result<PreparedPersistedMonteCarlo, PersistedMonteCarloError> {
    let combined = combine_persisted_overall_evaluation(
        persisted_results_json,
        configuration_json,
        market_type_name,
        false,
    )
    .map_err(map_combine_error)?;
    let result = combined
        .get("result")
        .ok_or(PersistedMonteCarloError::InvalidEvaluation)?;
    prepare_persisted_monte_carlo_result(result, settings)
}

fn prepare_persisted_monte_carlo_result(
    result: &Value,
    settings: &MonteCarloSettings,
) -> Result<PreparedPersistedMonteCarlo, PersistedMonteCarloError> {
    let orders = result
        .get("order_history")
        .and_then(Value::as_array)
        .ok_or(PersistedMonteCarloError::InvalidEvaluation)?;
    let mut trades = Vec::new();
    trades
        .try_reserve_exact(orders.len())
        .map_err(|_| PersistedMonteCarloError::WorkloadLimit)?;

    for order in orders {
        if order.get("close_date").is_none_or(Value::is_null) {
            continue;
        }

        let profit_loss = order
            .get("profit_loss")
            .and_then(Value::as_f64)
            .filter(|value| value.is_finite())
            .ok_or(PersistedMonteCarloError::InvalidTrade)?;
        let capital_at_open = if settings.risk_model == 1 {
            let capital = order
                .get("capital_at_open")
                .and_then(Value::as_f64)
                .filter(|value| value.is_finite() && *value > 0.0)
                .ok_or(PersistedMonteCarloError::InvalidTrade)?;
            Some(capital)
        } else {
            None
        };
        trades.push(MonteCarloTradeInput {
            profit_loss,
            capital_at_open,
        });
    }

    if trades.is_empty() {
        return Err(PersistedMonteCarloError::NoClosedTrades);
    }

    let trade_count =
        u64::try_from(trades.len()).map_err(|_| PersistedMonteCarloError::WorkloadLimit)?;
    let trades_per_simulation = if settings.trades_per_simulation == 0 {
        trade_count
    } else {
        settings.trades_per_simulation
    };
    if settings.method == 0 && trades_per_simulation != trade_count {
        return Err(PersistedMonteCarloError::InvalidConfiguration);
    }

    Ok(PreparedPersistedMonteCarlo {
        input: MonteCarloInput {
            trades,
            simulation_count: settings.simulation_count,
            trades_per_simulation,
            method: settings.method,
            risk_model: settings.risk_model,
            initial_capital: settings.initial_capital,
            random_seed: settings.random_seed,
        },
        trades_per_simulation,
    })
}

fn map_combine_error(error: CombineOverallError) -> PersistedMonteCarloError {
    match error {
        CombineOverallError::InvalidConfiguration => PersistedMonteCarloError::InvalidConfiguration,
        CombineOverallError::InvalidEvaluation => PersistedMonteCarloError::InvalidEvaluation,
        CombineOverallError::InvalidTrade => PersistedMonteCarloError::InvalidTrade,
        CombineOverallError::Overflow => PersistedMonteCarloError::NumericOverflow,
    }
}
