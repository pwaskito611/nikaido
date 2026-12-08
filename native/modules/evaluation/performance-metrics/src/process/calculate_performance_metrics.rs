use serde::Serialize;

use crate::kernel::config_input_parser::PerformanceMetricsInput;

#[derive(Debug, PartialEq, Eq)]
pub enum MetricsError {
    InvalidInput,
    InvalidTrade,
    Overflow,
}

#[derive(Debug, Serialize, PartialEq)]
#[serde(rename_all = "camelCase")]
pub struct PerformanceMetrics {
    pub has_profit_factor: bool,
    pub profit_factor: Option<f64>,
    pub closed_trade_count: u64,
    pub average_drawdown_percent: f64,
    pub maximum_drawdown_percent: f64,
    pub median_drawdown_percent: f64,
}

pub fn calculate_performance_metrics(
    input: &PerformanceMetricsInput,
) -> Result<PerformanceMetrics, MetricsError> {
    if !input.initial_capital.is_finite() || input.initial_capital <= 0.0 {
        return Err(MetricsError::InvalidInput);
    }

    let mut closed_trade_count = 0_u64;
    let mut gross_profit = 0.0;
    let mut gross_loss = 0.0;
    for trade in &input.trades {
        if trade.has_profit_loss && !trade.profit_loss.is_finite() {
            return Err(MetricsError::InvalidTrade);
        }
        if trade.portfolio_entry_rejected || !trade.is_closed || !trade.has_profit_loss {
            continue;
        }
        closed_trade_count = closed_trade_count
            .checked_add(1)
            .ok_or(MetricsError::Overflow)?;
        if trade.profit_loss > 0.0 {
            gross_profit += trade.profit_loss;
        } else if trade.profit_loss < 0.0 {
            gross_loss -= trade.profit_loss;
        }
        if !gross_profit.is_finite() || !gross_loss.is_finite() {
            return Err(MetricsError::Overflow);
        }
    }

    let has_profit_factor = closed_trade_count != 0 && (gross_profit > 0.0 || gross_loss > 0.0);
    let profit_factor = if has_profit_factor && gross_loss > 0.0 {
        let value = gross_profit / gross_loss;
        value.is_finite().then_some(value)
    } else {
        None
    };
    let mut movements = Vec::new();
    for movement in &input.movements {
        if !movement.capital_after.is_finite() {
            return Err(MetricsError::InvalidTrade);
        }
        if !movement.portfolio_entry_rejected {
            movements.push(movement);
        }
    }
    movements.sort_by_key(|movement| {
        (
            movement.timestamp_micros,
            movement.order_index,
            movement.fill_index,
        )
    });

    let mut peak_capital = input.initial_capital;
    let mut drawdown_sum = 0.0;
    let mut drawdown_count = 0.0;
    let mut maximum_drawdown_percent: f64 = 0.0;
    let mut drawdowns = Vec::new();
    for movement in movements {
        let capital = movement.capital_after;
        if capital >= peak_capital {
            peak_capital = capital;
            continue;
        }
        if peak_capital <= 0.0 {
            continue;
        }
        let drawdown = (peak_capital - capital) / peak_capital * 100.0;
        if !drawdown.is_finite() {
            return Err(MetricsError::Overflow);
        }
        drawdowns.push(drawdown);
        drawdown_sum += drawdown;
        drawdown_count += 1.0;
        maximum_drawdown_percent = maximum_drawdown_percent.max(drawdown);
        if !drawdown_sum.is_finite() {
            return Err(MetricsError::Overflow);
        }
    }
    drawdowns.sort_by(f64::total_cmp);
    let average_drawdown_percent = if drawdown_count == 0.0 {
        0.0
    } else {
        drawdown_sum / drawdown_count
    };
    let median_drawdown_percent = median(&drawdowns).unwrap_or(0.0);
    if !average_drawdown_percent.is_finite() || !median_drawdown_percent.is_finite() {
        return Err(MetricsError::Overflow);
    }

    Ok(PerformanceMetrics {
        has_profit_factor,
        profit_factor,
        closed_trade_count,
        average_drawdown_percent,
        maximum_drawdown_percent,
        median_drawdown_percent,
    })
}

fn median(values: &[f64]) -> Option<f64> {
    match values.len() {
        0 => None,
        length if length % 2 == 1 => values.get(length / 2).copied(),
        length => {
            Some((values.get(length / 2 - 1).copied()? + values.get(length / 2).copied()?) / 2.0)
        }
    }
}
