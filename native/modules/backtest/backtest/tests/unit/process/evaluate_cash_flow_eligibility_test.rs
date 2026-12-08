#![allow(clippy::unwrap_used)]

use run_backtest::domain::cash_flow_eligibility_error::CashFlowEligibilityError;
use run_backtest::domain::cash_flow_event_type::CashFlowEventType;
use run_backtest::domain::cash_flow_status::CashFlowStatus;
use run_backtest::domain::position_side::PositionSide;
use run_backtest::process::evaluate_cash_flow_eligibility::{
    CashFlowEligibilityInput, evaluate_cash_flow_eligibility,
};

fn eligible_input() -> CashFlowEligibilityInput {
    CashFlowEligibilityInput {
        include_cash_flows: true,
        event_type: CashFlowEventType::DividendAdjustment,
        has_ex_date: true,
        ex_date_timestamp_micros: 100,
        available_timestamp_micros: 50,
        candle_timestamp_micros: 200,
        status: CashFlowStatus::Confirmed,
        already_processed: false,
        has_open_position: true,
        side: PositionSide::Long,
        amount_per_unit: 0.5,
        quantity: 10.0,
    }
}

#[test]
fn eligible_event_yields_signed_amount() {
    let result = evaluate_cash_flow_eligibility(&eligible_input()).unwrap();

    assert!(result.is_eligible);
    assert_eq!(result.amount.to_f64(), 5.0);
}

#[test]
fn short_position_yields_negative_amount() {
    let mut input = eligible_input();
    input.side = PositionSide::Short;

    let result = evaluate_cash_flow_eligibility(&input).unwrap();

    assert_eq!(result.amount.to_f64(), -5.0);
}

#[test]
fn eligible_without_open_position_has_zero_amount() {
    let mut input = eligible_input();
    input.has_open_position = false;

    let result = evaluate_cash_flow_eligibility(&input).unwrap();

    assert!(result.is_eligible);
    assert_eq!(result.amount.raw(), 0);
}

#[test]
fn ineligible_conditions_each_block_the_flow() {
    let cases: [fn(&mut CashFlowEligibilityInput); 7] = [
        |input| input.include_cash_flows = false,
        |input| input.event_type = CashFlowEventType::Other,
        |input| input.has_ex_date = false,
        |input| input.ex_date_timestamp_micros = 300,
        |input| input.available_timestamp_micros = 150,
        |input| input.status = CashFlowStatus::Other,
        |input| input.already_processed = true,
    ];

    for mutate in cases {
        let mut input = eligible_input();
        mutate(&mut input);

        let result = evaluate_cash_flow_eligibility(&input).unwrap();

        assert!(!result.is_eligible);
        assert_eq!(result.amount.raw(), 0);
    }
}

#[test]
fn rejects_negative_or_non_finite_quantity() {
    for quantity in [-1.0, f64::NAN] {
        let mut input = eligible_input();
        input.quantity = quantity;

        assert_eq!(
            evaluate_cash_flow_eligibility(&input).err(),
            Some(CashFlowEligibilityError::InvalidArgument)
        );
    }
}

#[test]
fn invalid_amount_maps_to_invalid_value() {
    let mut input = eligible_input();
    input.amount_per_unit = 0.0;

    assert_eq!(
        evaluate_cash_flow_eligibility(&input).err(),
        Some(CashFlowEligibilityError::InvalidValue)
    );
}

#[test]
fn unrepresentable_amount_maps_to_overflow() {
    let mut input = eligible_input();
    input.amount_per_unit = 1.0e12;

    assert_eq!(
        evaluate_cash_flow_eligibility(&input).err(),
        Some(CashFlowEligibilityError::Overflow)
    );
}
