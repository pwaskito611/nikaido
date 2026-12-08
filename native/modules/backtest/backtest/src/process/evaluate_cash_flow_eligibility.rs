use numerical::fixed_point::Money;

use crate::domain::cash_flow_amount_error::CashFlowAmountError;
use crate::domain::cash_flow_eligibility_error::CashFlowEligibilityError;
use crate::domain::cash_flow_event_type::CashFlowEventType;
use crate::domain::cash_flow_status::CashFlowStatus;
use crate::domain::position_side::PositionSide;
use crate::process::calculate_cash_flow_amount::{CashFlowAmountInput, calculate_cash_flow_amount};

const QUANTITY_EPSILON: f64 = 1e-12;

pub struct CashFlowEligibilityInput {
    pub include_cash_flows: bool,
    pub event_type: CashFlowEventType,
    pub has_ex_date: bool,
    pub ex_date_timestamp_micros: i64,
    pub available_timestamp_micros: i64,
    pub candle_timestamp_micros: i64,
    pub status: CashFlowStatus,
    pub already_processed: bool,
    pub has_open_position: bool,
    pub side: PositionSide,
    pub amount_per_unit: f64,
    pub quantity: f64,
}

pub struct CashFlowEligibility {
    pub is_eligible: bool,
    pub amount: Money,
}

impl From<CashFlowAmountError> for CashFlowEligibilityError {
    fn from(error: CashFlowAmountError) -> Self {
        match error {
            CashFlowAmountError::InvalidInput => Self::InvalidValue,
            CashFlowAmountError::Overflow => Self::Overflow,
        }
    }
}

/// Decides whether a cash flow event applies and, if so, its signed amount.
pub fn evaluate_cash_flow_eligibility(
    input: &CashFlowEligibilityInput,
) -> Result<CashFlowEligibility, CashFlowEligibilityError> {
    // ── Phase 1: VALIDATE ──
    validate_input(input)?;

    // ── Phase 2: TRANSFORM ──
    let is_eligible = determine_eligibility(input);

    // ── Phase 3: OUTPUT ──
    let amount = calculate_amount(input, is_eligible)?;

    Ok(CashFlowEligibility {
        is_eligible,
        amount,
    })
}

// === Validation ===

fn validate_input(input: &CashFlowEligibilityInput) -> Result<(), CashFlowEligibilityError> {
    // Quantity must be finite and non-negative.
    if !input.quantity.is_finite() || input.quantity < 0.0 {
        return Err(CashFlowEligibilityError::InvalidArgument);
    }

    Ok(())
}

// === Eligibility ===

fn determine_eligibility(input: &CashFlowEligibilityInput) -> bool {
    // The event must be enabled, be a dividend adjustment, and have an ex-date.
    let is_enabled_dividend = input.include_cash_flows
        && input.event_type == CashFlowEventType::DividendAdjustment
        && input.has_ex_date;

    // The ex-date must have passed and the data must have been available
    // before it, so the backtest never uses information from the future.
    let is_time_valid = input.ex_date_timestamp_micros <= input.candle_timestamp_micros
        && input.available_timestamp_micros <= input.ex_date_timestamp_micros;

    // Only declared or confirmed events that were not yet processed qualify.
    let is_status_valid = match input.status {
        CashFlowStatus::Declared | CashFlowStatus::Confirmed => true,
        CashFlowStatus::Other => false,
    };

    is_enabled_dividend && is_time_valid && is_status_valid && !input.already_processed
}

// === Amount ===

fn calculate_amount(
    input: &CashFlowEligibilityInput,
    is_eligible: bool,
) -> Result<Money, CashFlowEligibilityError> {
    // No cash flow is applied without eligibility, an open position, and quantity.
    if !is_eligible || !input.has_open_position || input.quantity <= QUANTITY_EPSILON {
        return Ok(Money::ZERO);
    }

    // Calculate the signed cash flow amount for the open position.
    let amount = calculate_cash_flow_amount(&CashFlowAmountInput {
        amount_per_unit: input.amount_per_unit,
        quantity: input.quantity,
        side: input.side,
    })?;

    Ok(amount)
}

#[cfg(test)]
mod tests {
    use super::{CashFlowEligibilityInput, evaluate_cash_flow_eligibility};
    use crate::domain::cash_flow_event_type::CashFlowEventType;
    use crate::domain::cash_flow_status::CashFlowStatus;
    use crate::domain::position_side::PositionSide;

    #[test]
    fn unavailable_cash_flow_option_blocks_amount_without_rejecting_input() {
        let input = CashFlowEligibilityInput {
            include_cash_flows: false,
            event_type: CashFlowEventType::DividendAdjustment,
            has_ex_date: true,
            ex_date_timestamp_micros: 100,
            available_timestamp_micros: 50,
            candle_timestamp_micros: 200,
            status: CashFlowStatus::Confirmed,
            already_processed: false,
            has_open_position: true,
            side: PositionSide::Long,
            amount_per_unit: 1.0,
            quantity: 10.0,
        };
        let result = evaluate_cash_flow_eligibility(&input);

        assert!(matches!(
            result,
            Ok(value) if !value.is_eligible && value.amount.raw() == 0
        ));
    }
}
