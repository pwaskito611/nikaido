#![allow(clippy::unwrap_used)]

use run_backtest::domain::dynamic_slippage_error::DynamicSlippageError;
use run_backtest::domain::volume_type::VolumeType;
use run_backtest::process::calculate_dynamic_slippage::{
    DynamicSlippageInput, calculate_dynamic_slippage_pips,
};

fn base_input() -> DynamicSlippageInput {
    DynamicSlippageInput {
        filled_quantity: 100.0,
        pip_size: 0.0001,
        base_slippage: 0.5,
        volatility_factor: 0.0,
        volume_impact_factor: 0.0,
        spread_factor: 0.0,
        maximum_slippage: 10.0,
        is_entry: true,
        source_high: 1.2010,
        source_low: 1.2000,
        volume_type: VolumeType::Traded,
        volume: 10_000.0,
        bid_open: 1.2000,
        ask_open: 1.2002,
        bid_close: 1.2001,
        ask_close: 1.2005,
    }
}

fn assert_close(actual: f64, expected: f64) {
    assert!((actual - expected).abs() < 1e-9, "{actual} != {expected}");
}

#[test]
fn base_only_returns_base_slippage() {
    assert_close(calculate_dynamic_slippage_pips(&base_input()).unwrap(), 0.5);
}

#[test]
fn combines_enabled_components() {
    let mut input = base_input();
    input.volatility_factor = 0.1;
    input.volume_impact_factor = 2.0;
    input.spread_factor = 0.5;

    // Range 10 pips, impact sqrt(100 / 10000) = 0.1, entry spread 2 pips.
    let expected = 0.5 + 0.1 * 10.0 + 2.0 * 0.1 + 0.5 * 2.0;

    assert_close(calculate_dynamic_slippage_pips(&input).unwrap(), expected);
}

#[test]
fn exit_uses_closing_quote() {
    let mut input = base_input();
    input.spread_factor = 1.0;
    input.is_entry = false;

    // Closing spread is 4 pips.
    assert_close(calculate_dynamic_slippage_pips(&input).unwrap(), 0.5 + 4.0);
}

#[test]
fn caps_slippage_at_maximum() {
    let mut input = base_input();
    input.maximum_slippage = 0.25;

    assert_close(calculate_dynamic_slippage_pips(&input).unwrap(), 0.25);
}

#[test]
fn rejects_invalid_general_inputs() {
    let mut input = base_input();
    input.filled_quantity = 0.0;
    assert_eq!(
        calculate_dynamic_slippage_pips(&input),
        Err(DynamicSlippageError::InvalidInput)
    );

    let mut input = base_input();
    input.base_slippage = -1.0;
    assert_eq!(
        calculate_dynamic_slippage_pips(&input),
        Err(DynamicSlippageError::InvalidInput)
    );
}

#[test]
fn rejects_inverted_candle_range_when_volatility_enabled() {
    let mut input = base_input();
    input.volatility_factor = 1.0;
    input.source_high = 1.0;
    input.source_low = 2.0;

    assert_eq!(
        calculate_dynamic_slippage_pips(&input),
        Err(DynamicSlippageError::InvalidCandleRange)
    );
}

#[test]
fn volume_impact_rejects_tick_and_missing_volume() {
    let mut input = base_input();
    input.volume_impact_factor = 1.0;

    input.volume_type = VolumeType::Tick;
    assert_eq!(
        calculate_dynamic_slippage_pips(&input),
        Err(DynamicSlippageError::UnsupportedVolume)
    );

    input.volume_type = VolumeType::Unavailable;
    assert_eq!(
        calculate_dynamic_slippage_pips(&input),
        Err(DynamicSlippageError::InvalidVolume)
    );

    input.volume_type = VolumeType::Traded;
    input.volume = 0.0;
    assert_eq!(
        calculate_dynamic_slippage_pips(&input),
        Err(DynamicSlippageError::InvalidVolume)
    );
}

#[test]
fn rejects_crossed_quote_when_spread_enabled() {
    let mut input = base_input();
    input.spread_factor = 1.0;
    input.ask_open = 1.1990;

    assert_eq!(
        calculate_dynamic_slippage_pips(&input),
        Err(DynamicSlippageError::InvalidSpread)
    );
}

#[test]
fn reports_overflow_for_non_finite_combination() {
    let mut input = base_input();
    input.base_slippage = f64::MAX;
    input.volatility_factor = f64::MAX;
    input.source_high = 1.0e300;
    input.source_low = 0.0;
    input.maximum_slippage = f64::MAX;

    assert_eq!(
        calculate_dynamic_slippage_pips(&input),
        Err(DynamicSlippageError::Overflow)
    );
}
