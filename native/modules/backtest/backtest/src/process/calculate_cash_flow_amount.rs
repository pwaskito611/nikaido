use numerical::fixed_point::{Money, Price, Quantity, multiply};

use crate::domain::cash_flow_amount_error::CashFlowAmountError;
use crate::domain::position_side::PositionSide;

pub struct CashFlowAmountInput {
    pub amount_per_unit: f64,
    pub quantity: f64,
    pub side: PositionSide,
}

/// Signed cash flow for an open position: positive for long, negative for short.
pub fn calculate_cash_flow_amount(
    input: &CashFlowAmountInput,
) -> Result<Money, CashFlowAmountError> {
    // Validate amount and quantity before converting them.
    if !input.amount_per_unit.is_finite()
        || input.amount_per_unit <= 0.0
        || !input.quantity.is_finite()
        || input.quantity <= 0.0
    {
        return Err(CashFlowAmountError::InvalidInput);
    }

    // Convert both operands into fixed point; inputs are finite here, so the
    // only remaining failure is a value outside the representable range.
    let amount_per_unit =
        Price::from_f64(input.amount_per_unit).map_err(|_| CashFlowAmountError::Overflow)?;
    let quantity = Quantity::from_f64(input.quantity).map_err(|_| CashFlowAmountError::Overflow)?;

    // Calculate the cash flow using fixed-point multiplication.
    let amount = multiply(amount_per_unit, quantity).map_err(|_| CashFlowAmountError::Overflow)?;

    // Long positions produce positive cash flow; short positions negative.
    match input.side {
        PositionSide::Long => Ok(amount),
        PositionSide::Short => amount
            .checked_neg()
            .map_err(|_| CashFlowAmountError::Overflow),
    }
}

#[cfg(test)]
mod tests {
    use super::{CashFlowAmountInput, calculate_cash_flow_amount};
    use crate::domain::position_side::PositionSide;

    #[test]
    fn rejects_values_outside_the_fixed_point_range() {
        let input = CashFlowAmountInput {
            amount_per_unit: 1.0e12,
            quantity: 1.0,
            side: PositionSide::Long,
        };
        assert!(calculate_cash_flow_amount(&input).is_err());
    }
}
