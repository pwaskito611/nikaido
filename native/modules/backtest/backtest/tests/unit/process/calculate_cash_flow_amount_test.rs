#![allow(clippy::unwrap_used)]

use run_backtest::domain::cash_flow_amount_error::CashFlowAmountError;
use run_backtest::domain::position_side::PositionSide;
use run_backtest::process::calculate_cash_flow_amount::{
    CashFlowAmountInput, calculate_cash_flow_amount,
};

fn input(amount_per_unit: f64, quantity: f64, side: PositionSide) -> CashFlowAmountInput {
    CashFlowAmountInput {
        amount_per_unit,
        quantity,
        side,
    }
}

#[test]
fn long_position_receives_positive_amount() {
    let amount = calculate_cash_flow_amount(&input(0.5, 100.0, PositionSide::Long)).unwrap();

    assert_eq!(amount.to_f64(), 50.0);
}

#[test]
fn short_position_pays_negative_amount() {
    let amount = calculate_cash_flow_amount(&input(0.5, 100.0, PositionSide::Short)).unwrap();

    assert_eq!(amount.to_f64(), -50.0);
}

#[test]
fn rejects_non_positive_and_non_finite_operands() {
    for (amount, quantity) in [
        (0.0, 1.0),
        (-1.0, 1.0),
        (1.0, 0.0),
        (f64::NAN, 1.0),
        (1.0, f64::INFINITY),
    ] {
        assert_eq!(
            calculate_cash_flow_amount(&input(amount, quantity, PositionSide::Long)),
            Err(CashFlowAmountError::InvalidInput)
        );
    }
}

#[test]
fn reports_overflow_for_unrepresentable_operand() {
    assert_eq!(
        calculate_cash_flow_amount(&input(1.0e12, 1.0, PositionSide::Long)),
        Err(CashFlowAmountError::Overflow)
    );
}
