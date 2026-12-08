#![allow(clippy::expect_used)]

use monte_carlo::kernel::config_input_parser::{MonteCarloInput, MonteCarloTradeInput};
use monte_carlo::process::monte_carlo::{MonteCarloError, simulate_monte_carlo};

fn input(
    trades: Vec<MonteCarloTradeInput>,
    simulation_count: u64,
    trades_per_simulation: u64,
    method: i32,
    risk_model: i32,
    initial_capital: f64,
    random_seed: u32,
) -> MonteCarloInput {
    MonteCarloInput {
        trades,
        simulation_count,
        trades_per_simulation,
        method,
        risk_model,
        initial_capital,
        random_seed,
    }
}

fn trade(profit_loss: f64, capital_at_open: Option<f64>) -> MonteCarloTradeInput {
    MonteCarloTradeInput {
        profit_loss,
        capital_at_open,
    }
}

#[test]
fn shuffle_preserves_the_historical_trade_population_and_drawdowns() {
    let results = simulate_monte_carlo(&input(
        vec![trade(10.0, None), trade(-20.0, None)],
        2,
        2,
        0,
        0,
        100.0,
        43,
    ))
    .expect("valid shuffle simulations");

    assert_eq!(results.len(), 2);
    let first = results.first().expect("first shuffle simulation");
    let second = results.get(1).expect("second shuffle simulation");
    assert_eq!(first.final_equity, 90.0);
    assert_eq!(first.maximum_drawdown_amount, 20.0);
    assert_eq!(second.final_equity, 90.0);
}

#[test]
fn bootstrap_samples_with_replacement_and_is_seed_reproducible() {
    let simulation = input(
        vec![trade(10.0, None), trade(-5.0, None)],
        200,
        3,
        1,
        0,
        100.0,
        17,
    );
    let first = simulate_monte_carlo(&simulation).expect("first bootstrap simulation");
    let second = simulate_monte_carlo(&simulation).expect("repeat bootstrap simulation");

    assert_eq!(first, second);
    assert!(first.iter().any(|result| result.final_equity == 130.0));
}

#[test]
fn compounded_returns_scale_pl_by_each_trade_opening_capital() {
    let results =
        simulate_monte_carlo(&input(vec![trade(20.0, Some(100.0))], 1, 1, 1, 1, 500.0, 1))
            .expect("valid compounded simulation");

    assert_eq!(
        results
            .first()
            .expect("one compounded simulation")
            .final_equity,
        600.0
    );
}

#[test]
fn reports_overflow_when_equity_becomes_non_finite() {
    assert_eq!(
        simulate_monte_carlo(&input(vec![trade(f64::MAX, None)], 1, 1, 1, 0, f64::MAX, 1,)),
        Err(MonteCarloError::Overflow)
    );
}
