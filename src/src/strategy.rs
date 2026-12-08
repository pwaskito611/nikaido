//! Built-in strategy calculations used by the backtest event loop.

use numerical::fixed_point::SCALE;

const TREND_PERIOD: usize = 200;
const FAST_EMA_PERIOD: i128 = 20;
const SLOW_EMA_PERIOD: i128 = 50;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum StrategyError {
    InvalidArgument,
    InvalidValue,
    Overflow,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct PreviousCandle {
    pub low: Option<i64>,
    pub high: Option<i64>,
    pub bid_low: Option<i64>,
    pub ask_high: Option<i64>,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct StrategyDecision {
    pub signal: i32,
    pub stop_loss: Option<i64>,
    pub take_profit: Option<i64>,
    pub quantity: Option<i64>,
}

#[derive(Default)]
pub struct StrategyState {
    completed_fast: Option<i64>,
    completed_slow: Option<i64>,
    completed_closes: Vec<i64>,
    history_initialized: bool,
    pending_signal: i32,
    open_candle_timestamp: String,
    last_processed_close_timestamp: String,
}

struct CloseAnalysis {
    close: i64,
    fast_ema: i64,
    slow_ema: i64,
    pending_signal: i32,
}

#[allow(clippy::too_many_arguments)]
pub fn evaluate_strategy(
    state: &mut StrategyState,
    phase: i32,
    timestamp: &str,
    price: i64,
    bid: i64,
    ask: i64,
    previous: PreviousCandle,
    previous_closes: &[i64],
    capital: i64,
    pnl_per_price_unit: i64,
) -> Result<StrategyDecision, StrategyError> {
    if timestamp.is_empty() || !(0..=6).contains(&phase) {
        return Err(StrategyError::InvalidArgument);
    }

    if !state.history_initialized {
        initialize_history(state, previous_closes)?;
    }

    if phase == 0 {
        state.open_candle_timestamp = timestamp.to_string();
        let pending_signal = state.pending_signal;
        state.pending_signal = 0;
        return match pending_signal {
            1 | 2 => calculate_entry(
                bid,
                ask,
                previous,
                capital,
                pnl_per_price_unit,
                pending_signal,
            ),
            _ => Ok(StrategyDecision::default()),
        };
    }

    if phase != 6
        || (!state.open_candle_timestamp.is_empty() && state.open_candle_timestamp != timestamp)
        || state.last_processed_close_timestamp == timestamp
    {
        return Ok(StrategyDecision::default());
    }

    let analysis = analyze_close(state, price)?;
    state.last_processed_close_timestamp = timestamp.to_string();
    state.completed_fast = Some(analysis.fast_ema);
    state.completed_slow = Some(analysis.slow_ema);
    state.pending_signal = analysis.pending_signal;
    append_close(state, analysis.close);
    Ok(StrategyDecision::default())
}

fn initialize_history(state: &mut StrategyState, closes: &[i64]) -> Result<(), StrategyError> {
    for close in closes {
        let fast = next_ema(state.completed_fast, *close, FAST_EMA_PERIOD)?;
        let slow = next_ema(state.completed_slow, *close, SLOW_EMA_PERIOD)?;
        state.completed_fast = Some(fast);
        state.completed_slow = Some(slow);
        append_close(state, *close);
    }
    state.history_initialized = true;
    Ok(())
}

fn analyze_close(state: &StrategyState, price: i64) -> Result<CloseAnalysis, StrategyError> {
    let fast = next_ema(state.completed_fast, price, FAST_EMA_PERIOD)?;
    let slow = next_ema(state.completed_slow, price, SLOW_EMA_PERIOD)?;
    let mut pending_signal = 0;

    if state.completed_closes.len().saturating_add(1) >= TREND_PERIOD {
        let total = state
            .completed_closes
            .iter()
            .try_fold(i128::from(price), |sum, close| {
                sum.checked_add(i128::from(*close))
                    .ok_or(StrategyError::Overflow)
            })?;
        let trend_period = i128::try_from(TREND_PERIOD).map_err(|_| StrategyError::Overflow)?;
        let trend_average = round_divide(total, trend_period)?;
        let crossed_up = state
            .completed_fast
            .zip(state.completed_slow)
            .is_some_and(|(old_fast, old_slow)| old_fast <= old_slow && fast > slow);
        let crossed_down = state
            .completed_fast
            .zip(state.completed_slow)
            .is_some_and(|(old_fast, old_slow)| old_fast >= old_slow && fast < slow);
        pending_signal = if crossed_up && i128::from(price) > i128::from(trend_average) {
            1
        } else if crossed_down && i128::from(price) < i128::from(trend_average) {
            2
        } else {
            0
        };
    }

    Ok(CloseAnalysis {
        close: price,
        fast_ema: fast,
        slow_ema: slow,
        pending_signal,
    })
}

fn next_ema(previous: Option<i64>, price: i64, period: i128) -> Result<i64, StrategyError> {
    let Some(previous) = previous else {
        return Ok(price);
    };
    let numerator = i128::from(price)
        .checked_mul(2)
        .and_then(|current| {
            i128::from(previous)
                .checked_mul(period - 1)
                .and_then(|prior| current.checked_add(prior))
        })
        .ok_or(StrategyError::Overflow)?;
    let denominator = period.checked_add(1).ok_or(StrategyError::Overflow)?;
    round_divide(numerator, denominator)
}

fn append_close(state: &mut StrategyState, close: i64) {
    state.completed_closes.push(close);
    if state.completed_closes.len() > TREND_PERIOD - 1 {
        state.completed_closes.remove(0);
    }
}

#[allow(clippy::too_many_arguments)]
fn calculate_entry(
    bid: i64,
    ask: i64,
    previous: PreviousCandle,
    capital: i64,
    pnl_per_price_unit: i64,
    signal: i32,
) -> Result<StrategyDecision, StrategyError> {
    let is_long = signal == 1;
    let stop = if is_long {
        previous.bid_low.or(previous.low)
    } else {
        previous.ask_high.or(previous.high)
    };
    let Some(stop) = stop else {
        return Ok(StrategyDecision::default());
    };
    let entry = if is_long { ask } else { bid };
    let risk_distance = i128::from(entry)
        .checked_sub(i128::from(stop))
        .ok_or(StrategyError::Overflow)?;
    let absolute_risk = risk_distance.checked_abs().ok_or(StrategyError::Overflow)?;

    if absolute_risk == 0
        || (is_long && stop >= entry)
        || (!is_long && stop <= entry)
        || capital <= 0
        || pnl_per_price_unit <= 0
    {
        return Ok(StrategyDecision::default());
    }

    let risk_budget = round_divide(i128::from(capital), 100)?;
    let quantity_numerator = i128::from(risk_budget)
        .checked_mul(i128::from(SCALE))
        .and_then(|value| value.checked_mul(i128::from(SCALE)))
        .ok_or(StrategyError::Overflow)?;
    let quantity_denominator = absolute_risk
        .checked_mul(i128::from(pnl_per_price_unit))
        .ok_or(StrategyError::Overflow)?;
    let quantity = round_divide(quantity_numerator, quantity_denominator)?;
    if quantity <= 0 {
        return Ok(StrategyDecision::default());
    }

    let target_offset = absolute_risk
        .checked_mul(2)
        .ok_or(StrategyError::Overflow)?;
    let target = if is_long {
        i128::from(entry).checked_add(target_offset)
    } else {
        i128::from(entry).checked_sub(target_offset)
    }
    .ok_or(StrategyError::Overflow)?;
    let take_profit = i64::try_from(target).map_err(|_| StrategyError::Overflow)?;

    Ok(StrategyDecision {
        signal,
        stop_loss: Some(stop),
        take_profit: Some(take_profit),
        quantity: Some(quantity),
    })
}

fn round_divide(numerator: i128, denominator: i128) -> Result<i64, StrategyError> {
    if denominator <= 0 {
        return Err(StrategyError::InvalidValue);
    }

    let mut quotient = numerator
        .checked_div(denominator)
        .ok_or(StrategyError::Overflow)?;
    let remainder = numerator
        .checked_rem(denominator)
        .ok_or(StrategyError::Overflow)?
        .checked_abs()
        .ok_or(StrategyError::Overflow)?;
    let twice_remainder = remainder.checked_mul(2).ok_or(StrategyError::Overflow)?;
    if twice_remainder >= denominator {
        quotient = quotient
            .checked_add(if numerator < 0 { -1 } else { 1 })
            .ok_or(StrategyError::Overflow)?;
    }
    i64::try_from(quotient).map_err(|_| StrategyError::Overflow)
}
