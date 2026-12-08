use crate::kernel::config_input_parser::MonteCarloInput;

const MT_STATE_LENGTH: usize = 624;
const MT_STATE_OFFSET: usize = 397;

#[derive(Debug, PartialEq, Eq)]
pub enum MonteCarloError {
    InvalidTrade,
    Overflow,
    InternalInvariant,
}

#[derive(Debug, PartialEq)]
pub struct SimulationResult {
    pub final_equity: f64,
    pub maximum_drawdown_percent: f64,
    pub maximum_drawdown_amount: f64,
}

struct Mt19937 {
    state: Vec<u32>,
    index: usize,
}

impl Mt19937 {
    fn new(seed: u32) -> Result<Self, MonteCarloError> {
        let mut state = Vec::new();
        state
            .try_reserve_exact(MT_STATE_LENGTH)
            .map_err(|_| MonteCarloError::Overflow)?;
        state.push(seed);
        for index in 1..MT_STATE_LENGTH {
            let previous = state
                .last()
                .copied()
                .ok_or(MonteCarloError::InternalInvariant)?;
            let index = u32::try_from(index).map_err(|_| MonteCarloError::InternalInvariant)?;
            state.push(
                1_812_433_253_u32
                    .wrapping_mul(previous ^ (previous >> 30))
                    .wrapping_add(index),
            );
        }

        Ok(Self {
            state,
            index: MT_STATE_LENGTH,
        })
    }

    fn next_u32(&mut self) -> Result<u32, MonteCarloError> {
        if self.index >= MT_STATE_LENGTH {
            self.twist()?;
        }
        let mut value = self
            .state
            .get(self.index)
            .copied()
            .ok_or(MonteCarloError::InternalInvariant)?;
        self.index += 1;
        value ^= value >> 11;
        value ^= (value << 7) & 0x9d2c_5680;
        value ^= (value << 15) & 0xefc6_0000;
        value ^= value >> 18;

        Ok(value)
    }

    fn bounded_random(&mut self, bound: u64) -> Result<u64, MonteCarloError> {
        if bound == 0 {
            return Err(MonteCarloError::InternalInvariant);
        }
        let threshold = bound.wrapping_neg() % bound;
        loop {
            let high = u64::from(self.next_u32()?);
            let low = u64::from(self.next_u32()?);
            let value = (high << 32) | low;
            if value >= threshold {
                return Ok(value % bound);
            }
        }
    }

    fn twist(&mut self) -> Result<(), MonteCarloError> {
        if self.state.len() != MT_STATE_LENGTH {
            return Err(MonteCarloError::InternalInvariant);
        }
        for index in 0..MT_STATE_LENGTH {
            let next_index = (index + 1) % MT_STATE_LENGTH;
            let offset_index = (index + MT_STATE_OFFSET) % MT_STATE_LENGTH;
            let current = self
                .state
                .get(index)
                .copied()
                .ok_or(MonteCarloError::InternalInvariant)?;
            let next = self
                .state
                .get(next_index)
                .copied()
                .ok_or(MonteCarloError::InternalInvariant)?;
            let offset = self
                .state
                .get(offset_index)
                .copied()
                .ok_or(MonteCarloError::InternalInvariant)?;
            let combined = (current & 0x8000_0000) | (next & 0x7fff_ffff);
            let matrix = if combined & 1 == 0 { 0 } else { 0x9908_b0df };
            let value = offset ^ (combined >> 1) ^ matrix;
            let state_value = self
                .state
                .get_mut(index)
                .ok_or(MonteCarloError::InternalInvariant)?;
            *state_value = value;
        }
        self.index = 0;

        Ok(())
    }
}

pub fn simulate_monte_carlo(
    input: &MonteCarloInput,
) -> Result<Vec<SimulationResult>, MonteCarloError> {
    let trade_count = u64::try_from(input.trades.len()).map_err(|_| MonteCarloError::Overflow)?;
    let simulation_count =
        usize::try_from(input.simulation_count).map_err(|_| MonteCarloError::Overflow)?;
    let trades_per_simulation =
        usize::try_from(input.trades_per_simulation).map_err(|_| MonteCarloError::Overflow)?;
    let mut indices = Vec::new();
    indices
        .try_reserve_exact(input.trades.len())
        .map_err(|_| MonteCarloError::Overflow)?;
    indices.extend(0..trade_count);

    let mut results = Vec::new();
    results
        .try_reserve_exact(simulation_count)
        .map_err(|_| MonteCarloError::Overflow)?;
    let mut engine = Mt19937::new(input.random_seed)?;

    for _ in 0..simulation_count {
        if input.method == 0 {
            shuffle_indices(&mut indices, trade_count, &mut engine)?;
        }
        let mut equity = input.initial_capital;
        let mut peak_equity = input.initial_capital;
        let mut maximum_drawdown_amount = 0.0_f64;
        let mut maximum_drawdown_percent = 0.0_f64;

        for step in 0..trades_per_simulation {
            let trade_index = if input.method == 0 {
                indices
                    .get(step)
                    .copied()
                    .ok_or(MonteCarloError::InternalInvariant)?
            } else {
                engine.bounded_random(trade_count)?
            };
            let trade_index =
                usize::try_from(trade_index).map_err(|_| MonteCarloError::Overflow)?;
            let trade = input
                .trades
                .get(trade_index)
                .ok_or(MonteCarloError::InternalInvariant)?;
            let next_equity = if input.risk_model == 0 {
                equity + trade.profit_loss
            } else {
                let capital_at_open = trade.capital_at_open.ok_or(MonteCarloError::InvalidTrade)?;
                equity * (1.0 + trade.profit_loss / capital_at_open)
            };
            if !next_equity.is_finite() {
                return Err(MonteCarloError::Overflow);
            }
            if next_equity <= 0.0 {
                equity = 0.0;
                maximum_drawdown_amount = maximum_drawdown_amount.max(peak_equity);
                maximum_drawdown_percent = 100.0;
                break;
            }

            equity = next_equity;
            peak_equity = peak_equity.max(equity);
            let drawdown_amount = peak_equity - equity;
            let drawdown_percent = if peak_equity > 0.0 {
                drawdown_amount / peak_equity * 100.0
            } else {
                100.0
            };
            maximum_drawdown_amount = maximum_drawdown_amount.max(drawdown_amount);
            maximum_drawdown_percent = maximum_drawdown_percent.max(drawdown_percent);
        }

        results.push(SimulationResult {
            final_equity: equity,
            maximum_drawdown_percent,
            maximum_drawdown_amount,
        });
    }

    Ok(results)
}

fn shuffle_indices(
    indices: &mut [u64],
    trade_count: u64,
    engine: &mut Mt19937,
) -> Result<(), MonteCarloError> {
    for index in (2..=trade_count).rev() {
        let swap_index = engine.bounded_random(index)?;
        let left = usize::try_from(index - 1).map_err(|_| MonteCarloError::Overflow)?;
        let right = usize::try_from(swap_index).map_err(|_| MonteCarloError::Overflow)?;
        if left >= indices.len() || right >= indices.len() {
            return Err(MonteCarloError::InternalInvariant);
        }
        indices.swap(left, right);
    }

    Ok(())
}
