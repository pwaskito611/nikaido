use crate::domain::dynamic_slippage_error::DynamicSlippageError;
use crate::domain::volume_type::VolumeType;

pub struct DynamicSlippageInput {
    pub filled_quantity: f64,
    pub pip_size: f64,
    pub base_slippage: f64,
    pub volatility_factor: f64,
    pub volume_impact_factor: f64,
    pub spread_factor: f64,
    pub maximum_slippage: f64,
    pub is_entry: bool,
    pub source_high: f64,
    pub source_low: f64,
    pub volume_type: VolumeType,
    pub volume: f64,
    pub bid_open: f64,
    pub ask_open: f64,
    pub bid_close: f64,
    pub ask_close: f64,
}

/// Slippage in pips: base plus enabled volatility, volume, and spread impacts,
/// capped at the configured maximum.
pub fn calculate_dynamic_slippage_pips(
    input: &DynamicSlippageInput,
) -> Result<f64, DynamicSlippageError> {
    // ── Phase 1: VALIDATE ──
    validate_input(input)?;

    // ── Phase 2: TRANSFORM ──
    // Components are evaluated in a fixed order so error precedence is stable.
    let volatility_pips = calculate_volatility_pips(input)?;
    let volume_impact_pips = calculate_volume_impact_pips(input)?;
    let spread_pips = calculate_spread_pips(input)?;

    // ── Phase 3: OUTPUT ──
    combine_components(input, volatility_pips, volume_impact_pips, spread_pips)
}

// === Validation ===

fn validate_input(input: &DynamicSlippageInput) -> Result<(), DynamicSlippageError> {
    // Quantity and pip size must be finite and strictly positive.
    let positive_inputs = [input.filled_quantity, input.pip_size];

    // Slippage parameters must be finite and non-negative.
    let non_negative_inputs = [
        input.base_slippage,
        input.volatility_factor,
        input.volume_impact_factor,
        input.spread_factor,
        input.maximum_slippage,
    ];

    let positive_valid = positive_inputs
        .iter()
        .all(|value| value.is_finite() && *value > 0.0);
    let non_negative_valid = non_negative_inputs
        .iter()
        .all(|value| value.is_finite() && *value >= 0.0);

    if !positive_valid || !non_negative_valid {
        return Err(DynamicSlippageError::InvalidInput);
    }

    Ok(())
}

// === Components ===

fn calculate_volatility_pips(input: &DynamicSlippageInput) -> Result<f64, DynamicSlippageError> {
    // Volatility slippage is skipped when its factor is disabled.
    if input.volatility_factor <= 0.0 {
        return Ok(0.0);
    }

    // The source candle range must be finite and not inverted.
    if !input.source_high.is_finite()
        || !input.source_low.is_finite()
        || input.source_high < input.source_low
    {
        return Err(DynamicSlippageError::InvalidCandleRange);
    }

    // Express the candle range in pips.
    Ok((input.source_high - input.source_low) / input.pip_size)
}

fn calculate_volume_impact_pips(input: &DynamicSlippageInput) -> Result<f64, DynamicSlippageError> {
    // Volume impact is skipped when its factor is disabled.
    if input.volume_impact_factor <= 0.0 {
        return Ok(0.0);
    }

    // Only traded volume can express market impact.
    match input.volume_type {
        VolumeType::Tick => return Err(DynamicSlippageError::UnsupportedVolume),
        VolumeType::Other => return Err(DynamicSlippageError::UnsupportedVolume),
        VolumeType::Unavailable => return Err(DynamicSlippageError::InvalidVolume),
        VolumeType::Traded => {}
    }

    // Traded volume must be finite and strictly positive.
    if !input.volume.is_finite() || input.volume <= 0.0 {
        return Err(DynamicSlippageError::InvalidVolume);
    }

    // Impact grows with the square root of the share of volume consumed.
    Ok((input.filled_quantity / input.volume).sqrt())
}

fn calculate_spread_pips(input: &DynamicSlippageInput) -> Result<f64, DynamicSlippageError> {
    // Spread slippage is skipped when its factor is disabled.
    if input.spread_factor <= 0.0 {
        return Ok(0.0);
    }

    // Entries use the opening quote and exits use the closing quote.
    let (bid, ask) = if input.is_entry {
        (input.bid_open, input.ask_open)
    } else {
        (input.bid_close, input.ask_close)
    };

    // The quote must be finite and not crossed.
    if !bid.is_finite() || !ask.is_finite() || ask < bid {
        return Err(DynamicSlippageError::InvalidSpread);
    }

    // Express the spread in pips.
    Ok((ask - bid) / input.pip_size)
}

// === Combination ===

fn combine_components(
    input: &DynamicSlippageInput,
    volatility_pips: f64,
    volume_impact_pips: f64,
    spread_pips: f64,
) -> Result<f64, DynamicSlippageError> {
    // Combine the base slippage and enabled impact components.
    let slippage = input.base_slippage
        + input.volatility_factor * volatility_pips
        + input.volume_impact_factor * volume_impact_pips
        + input.spread_factor * spread_pips;

    if !slippage.is_finite() {
        return Err(DynamicSlippageError::Overflow);
    }

    // Enforce the configured maximum slippage.
    Ok(slippage.min(input.maximum_slippage))
}

#[cfg(test)]
mod tests {
    use super::{DynamicSlippageInput, calculate_dynamic_slippage_pips};
    use crate::domain::volume_type::VolumeType;

    #[test]
    fn disabled_components_do_not_require_unused_market_fields() {
        let input = DynamicSlippageInput {
            filled_quantity: 1.0,
            pip_size: 0.0001,
            base_slippage: 0.25,
            volatility_factor: 0.0,
            volume_impact_factor: 0.0,
            spread_factor: 0.0,
            maximum_slippage: 10.0,
            is_entry: true,
            source_high: f64::NAN,
            source_low: f64::NAN,
            volume_type: VolumeType::Unavailable,
            volume: f64::NAN,
            bid_open: f64::NAN,
            ask_open: f64::NAN,
            bid_close: f64::NAN,
            ask_close: f64::NAN,
        };
        assert_eq!(calculate_dynamic_slippage_pips(&input), Ok(0.25));
    }
}
