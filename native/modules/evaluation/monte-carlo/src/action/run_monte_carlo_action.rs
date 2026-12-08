use serde_json::{Value, json};

use crate::kernel::config_input_parser::{MonteCarloInput, MonteCarloTradeInput};
use crate::process::monte_carlo::{MonteCarloError, simulate_monte_carlo};

#[derive(Debug, PartialEq, Eq)]
pub struct ActionError {
    pub code: &'static str,
    pub message: &'static str,
    pub exit_code: u8,
}

pub fn run_monte_carlo_action(input: &MonteCarloInput) -> Result<Value, ActionError> {
    validate_input(input)?;
    let results = simulate_monte_carlo(input).map_err(map_process_error)?;
    let mut equities = Vec::new();
    let mut drawdowns = Vec::new();
    let mut drawdown_amounts = Vec::new();
    equities
        .try_reserve_exact(results.len())
        .map_err(|_| map_process_error(MonteCarloError::Overflow))?;
    drawdowns
        .try_reserve_exact(results.len())
        .map_err(|_| map_process_error(MonteCarloError::Overflow))?;
    drawdown_amounts
        .try_reserve_exact(results.len())
        .map_err(|_| map_process_error(MonteCarloError::Overflow))?;
    for result in results {
        equities.push(result.final_equity);
        drawdowns.push(result.maximum_drawdown_percent);
        drawdown_amounts.push(result.maximum_drawdown_amount);
    }

    Ok(json!({
        "equities": equities,
        "drawdowns": drawdowns,
        "drawdownAmounts": drawdown_amounts,
    }))
}

fn validate_input(input: &MonteCarloInput) -> Result<(), ActionError> {
    if input.trades.is_empty()
        || input.simulation_count == 0
        || input.trades_per_simulation == 0
        || !input.initial_capital.is_finite()
        || input.initial_capital <= 0.0
        || !matches!(input.method, 0 | 1)
        || !matches!(input.risk_model, 0 | 1)
    {
        return Err(invalid_configuration());
    }

    let trade_count = u64::try_from(input.trades.len()).map_err(|_| invalid_configuration())?;
    if input.method == 0 && input.trades_per_simulation != trade_count {
        return Err(invalid_configuration());
    }

    for trade in &input.trades {
        validate_trade(trade, input.risk_model)?;
    }

    Ok(())
}

fn validate_trade(trade: &MonteCarloTradeInput, risk_model: i32) -> Result<(), ActionError> {
    if !trade.profit_loss.is_finite() {
        return Err(invalid_trade());
    }
    if risk_model == 1
        && trade
            .capital_at_open
            .is_none_or(|capital| !capital.is_finite() || capital <= 0.0)
    {
        return Err(invalid_trade());
    }

    Ok(())
}

fn map_process_error(error: MonteCarloError) -> ActionError {
    match error {
        MonteCarloError::InvalidTrade => invalid_trade(),
        MonteCarloError::Overflow => ActionError {
            code: "evaluation_overflow",
            message: "Monte Carlo simulation exceeded numeric or allocation limits.",
            exit_code: 2,
        },
        MonteCarloError::InternalInvariant => ActionError {
            code: "internal_error",
            message: "Monte Carlo simulation encountered an internal state error.",
            exit_code: 1,
        },
    }
}

fn invalid_configuration() -> ActionError {
    ActionError {
        code: "invalid_configuration",
        message: "The Monte Carlo simulation configuration is invalid.",
        exit_code: 2,
    }
}

fn invalid_trade() -> ActionError {
    ActionError {
        code: "invalid_evaluation_trade",
        message: "A Monte Carlo trade contains an invalid value.",
        exit_code: 2,
    }
}
