use std::collections::HashMap;

use numerical::fixed_point::{Money, Quantity, SCALE};
use serde_json::Value;

use crate::process::run_backtest_runtime::{BacktestRuntimeResult, OrderRecord};
use crate::repo::market_data_snapshot::MarketDataSnapshot;

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct WorkerRange {
    pub from: String,
    pub to: String,
    pub from_micros: i64,
    pub to_micros: i64,
    pub candle_count: u64,
}

#[derive(Debug, PartialEq, Eq)]
pub enum MergeError {
    InvalidDecisionIndex,
    InvalidPortfolioValue,
    InvalidWorkerRange,
}

pub fn split_worker_ranges(
    snapshot: &MarketDataSnapshot,
    from: &str,
    to: &str,
    requested_workers: usize,
) -> Result<Vec<WorkerRange>, MergeError> {
    // Keep equal-timestamp candles together so workers never split one candle's event sequence.
    let timestamps: Vec<(&str, i64)> = snapshot
        .candles
        .iter()
        .filter(|candle| candle.timestamp.as_str() >= from && candle.timestamp.as_str() <= to)
        .map(|candle| (candle.timestamp.as_str(), candle.timestamp_micros))
        .fold(Vec::new(), |mut values, timestamp| {
            if values.last().map(|value| value.0) != Some(timestamp.0) {
                values.push(timestamp);
            }
            values
        });
    let worker_count = requested_workers.min(timestamps.len());
    if worker_count == 0 {
        return Ok(Vec::new());
    }

    // Distribute remainder candles to the earliest ranges for balanced work.
    let base_size = timestamps.len() / worker_count;
    let remainder = timestamps.len() % worker_count;
    let mut ranges = Vec::with_capacity(worker_count);
    let mut start = 0;
    for worker_index in 0..worker_count {
        let length = base_size + usize::from(worker_index < remainder);
        let end = start + length - 1;
        let (from, from_micros) = timestamps
            .get(start)
            .copied()
            .ok_or(MergeError::InvalidWorkerRange)?;
        let (to, to_micros) = timestamps
            .get(end)
            .copied()
            .ok_or(MergeError::InvalidWorkerRange)?;
        let candle_count = snapshot
            .candles
            .iter()
            .filter(|candle| candle.timestamp.as_str() >= from && candle.timestamp.as_str() <= to)
            .count();
        ranges.push(WorkerRange {
            from: from.to_string(),
            to: to.to_string(),
            from_micros,
            to_micros,
            candle_count: u64::try_from(candle_count)
                .map_err(|_| MergeError::InvalidWorkerRange)?,
        });
        start = end + 1;
    }
    Ok(ranges)
}

pub fn merge_worker_results(
    mut worker_results: Vec<(WorkerRange, BacktestRuntimeResult)>,
    initial_capital: f64,
) -> Result<BacktestRuntimeResult, MergeError> {
    let initial_capital_raw = money_raw(initial_capital)?;
    // Process ranges chronologically so result and order identifiers are stable.
    worker_results.sort_by(|left, right| left.0.from.cmp(&right.0.from));
    let mut results = Vec::new();
    let mut orders = Vec::new();
    let mut cash_flows = Vec::new();
    let mut evaluated_candle_count = 0_u64;

    for (range, mut worker_result) in worker_results {
        evaluated_candle_count = evaluated_candle_count
            .checked_add(range.candle_count)
            .ok_or(MergeError::InvalidWorkerRange)?;
        // Retain only decisions in this worker's active range; warmup and continuation are internal.
        let mut decision_indices = vec![None; worker_result.results.len()];
        for (index, decision) in worker_result.results.into_iter().enumerate() {
            if decision.candle.price_date < range.from || decision.candle.price_date > range.to {
                continue;
            }
            let Some(decision_index) = decision_indices.get_mut(index) else {
                return Err(MergeError::InvalidDecisionIndex);
            };
            *decision_index = Some(results.len());
            results.push(decision);
        }

        // Remap worker-local order IDs and decision indices before concatenating records.
        let mut order_ids = HashMap::new();
        for mut order in worker_result.order_history {
            let Some(Some(merged_index)) = decision_indices.get(order.entry_decision_index) else {
                return Err(MergeError::InvalidDecisionIndex);
            };
            order.entry_decision_index = *merged_index;
            let original_order_id = order.id;
            order.id =
                u64::try_from(orders.len() + 1).map_err(|_| MergeError::InvalidPortfolioValue)?;
            order_ids.insert(original_order_id, order.id);
            orders.push(order);
        }
        for cash_flow in &mut worker_result.cash_flows {
            let Some(original_order_id) = cash_flow.get("order_id").and_then(Value::as_u64) else {
                continue;
            };
            if let Some(order_id) = order_ids.get(&original_order_id) {
                if let Some(fields) = cash_flow.as_object_mut() {
                    fields.insert("order_id".to_string(), Value::from(*order_id));
                }
            }
        }
        cash_flows.extend(worker_result.cash_flows);
    }

    synchronize_portfolio(&mut orders, &mut cash_flows, initial_capital_raw)?;
    for order in &orders {
        if order.portfolio_entry_rejected == Some(true) {
            if let Some(decision) = results.get_mut(order.entry_decision_index) {
                decision.entry_order_status = "rejected".to_string();
                decision.entry_rejection_reason =
                    Some("insufficient_portfolio_capital".to_string());
            }
        }
    }
    let mut total_trade_costs_raw = 0_i64;
    let mut gross_realized_profit_loss_raw = 0_i64;
    let mut cash_flow_total_raw = 0_i64;
    let mut realized_profit_loss_raw = 0_i64;
    for order in &orders {
        total_trade_costs_raw =
            checked_add(total_trade_costs_raw, sum_trade_costs(&order.trade_costs)?)?;
        realized_profit_loss_raw = checked_add(
            realized_profit_loss_raw,
            money_raw(order.realized_profit_loss)?,
        )?;
        for fill in &order.exit_fills {
            let gross = fill
                .gross_profit_loss
                .ok_or(MergeError::InvalidPortfolioValue)?;
            gross_realized_profit_loss_raw =
                checked_add(gross_realized_profit_loss_raw, money_raw(gross)?)?;
        }
    }
    for flow in &cash_flows {
        let amount = flow
            .get("amount")
            .and_then(Value::as_f64)
            .ok_or(MergeError::InvalidPortfolioValue)?;
        cash_flow_total_raw = checked_add(cash_flow_total_raw, money_raw(amount)?)?;
    }
    let ending_capital_raw = checked_add(
        checked_add(initial_capital_raw, realized_profit_loss_raw)?,
        cash_flow_total_raw,
    )?;

    Ok(BacktestRuntimeResult {
        initial_capital: fixed_to_f64(initial_capital_raw),
        ending_capital: fixed_to_f64(ending_capital_raw),
        gross_realized_profit_loss: fixed_to_f64(gross_realized_profit_loss_raw),
        realized_profit_loss: fixed_to_f64(realized_profit_loss_raw),
        total_trade_costs: fixed_to_f64(total_trade_costs_raw),
        cash_flow_total: fixed_to_f64(cash_flow_total_raw),
        evaluated_candle_count,
        cash_flows: cash_flows.into_iter().collect(),
        results,
        order_history: orders,
    })
}

fn synchronize_portfolio(
    orders: &mut [OrderRecord],
    cash_flows: &mut [Value],
    initial_capital: i64,
) -> Result<(), MergeError> {
    // Replay entries, exits, and position cash flows on one portfolio timeline.
    let mut events = Vec::new();
    for (order_index, order) in orders.iter().enumerate() {
        events.push(PortfolioEvent {
            timestamp: order.open_date.clone(),
            kind: PortfolioEventKind::Entry(order_index),
        });
        for (fill_index, fill) in order.exit_fills.iter().enumerate() {
            events.push(PortfolioEvent {
                timestamp: fill.date.clone(),
                kind: PortfolioEventKind::Exit(order_index, fill_index),
            });
        }
    }
    for (flow_index, flow) in cash_flows.iter().enumerate() {
        if let (Some(timestamp), Some(order_id)) = (
            flow.get("recognized_at").and_then(Value::as_str),
            flow.get("order_id").and_then(Value::as_u64),
        ) {
            if let Some(order_index) = orders.iter().position(|order| order.id == order_id) {
                events.push(PortfolioEvent {
                    timestamp: timestamp.to_string(),
                    kind: PortfolioEventKind::CashFlow(order_index, flow_index),
                });
            }
        }
    }
    // Apply exits and cash flows before entries at the same timestamp.
    events.sort_by(|left, right| {
        left.timestamp.cmp(&right.timestamp).then_with(|| {
            left.kind
                .priority()
                .cmp(&right.kind.priority())
                .then_with(|| left.kind.order_index().cmp(&right.kind.order_index()))
        })
    });

    // Reserve stop risk while positions are open and scale each worker's local sizing.
    let mut capital = initial_capital;
    let mut reserved_risk = 0_i64;
    let mut allocated_risks = vec![0_i64; orders.len()];
    let mut allocation_factors = vec![SCALE; orders.len()];
    let mut closed_profit_loss = vec![0_i64; orders.len()];

    for event in events {
        match event.kind {
            PortfolioEventKind::Entry(order_index) => {
                let order = orders
                    .get_mut(order_index)
                    .ok_or(MergeError::InvalidPortfolioValue)?;
                let allocation_factor = allocation_factors
                    .get_mut(order_index)
                    .ok_or(MergeError::InvalidPortfolioValue)?;
                let allocated_risk = allocated_risks
                    .get_mut(order_index)
                    .ok_or(MergeError::InvalidPortfolioValue)?;
                let requested_risk = money_raw(order.requested_risk_amount)?.max(0);
                let local_capital = money_raw(order.capital_at_open)?.max(1);
                let adjusted_risk = scale_by_ratio(requested_risk, capital.max(0), local_capital)?;
                let entry_costs = order.entry_fills.iter().try_fold(0_i64, |total, fill| {
                    checked_add(total, sum_trade_costs(&fill.trade_costs)?)
                })?;
                let available = capital
                    .checked_sub(reserved_risk)
                    .ok_or(MergeError::InvalidPortfolioValue)?
                    .max(0);
                let demand = checked_add(adjusted_risk, entry_costs)?;
                let factor = if capital <= 0 {
                    0
                } else if demand > available && demand > 0 {
                    fixed_ratio(available, demand)?
                } else {
                    SCALE
                };
                *allocation_factor = factor.min(SCALE);
                *allocated_risk = multiply_ratio(adjusted_risk, *allocation_factor)?;
                reserved_risk = checked_add(reserved_risk, *allocated_risk)?;
                order.capital_at_open = fixed_to_f64(capital);
                capital = capital
                    .checked_sub(multiply_ratio(entry_costs, *allocation_factor)?)
                    .ok_or(MergeError::InvalidPortfolioValue)?;
            }
            PortfolioEventKind::Exit(order_index, fill_index) => {
                let order = orders
                    .get(order_index)
                    .ok_or(MergeError::InvalidPortfolioValue)?;
                let fill = order
                    .exit_fills
                    .get(fill_index)
                    .ok_or(MergeError::InvalidPortfolioValue)?;
                let factor = *allocation_factors
                    .get(order_index)
                    .ok_or(MergeError::InvalidPortfolioValue)?;
                let position_size = quantity_raw(order.position_size)?;
                if position_size <= 0 {
                    return Err(MergeError::InvalidPortfolioValue);
                }
                let quantity = quantity_raw(fill.quantity)?;
                let release_ratio = fixed_ratio(quantity, position_size)?.min(SCALE);
                let allocated_risk = allocated_risks
                    .get(order_index)
                    .copied()
                    .ok_or(MergeError::InvalidPortfolioValue)?;
                let released_risk = multiply_ratio(allocated_risk, release_ratio)?;
                let fill_remaining = quantity_raw(fill.remaining_quantity)?;
                reserved_risk = reserved_risk
                    .checked_sub(released_risk)
                    .ok_or(MergeError::InvalidPortfolioValue)?
                    .max(0);
                let profit_loss = multiply_ratio(
                    money_raw(fill.profit_loss.ok_or(MergeError::InvalidPortfolioValue)?)?,
                    factor,
                )?;
                capital = checked_add(capital, profit_loss)?;
                let fill = orders
                    .get_mut(order_index)
                    .and_then(|order| order.exit_fills.get_mut(fill_index))
                    .ok_or(MergeError::InvalidPortfolioValue)?;
                fill.capital_after = Some(fixed_to_f64(capital));
                let closed_total = closed_profit_loss
                    .get_mut(order_index)
                    .ok_or(MergeError::InvalidPortfolioValue)?;
                *closed_total = checked_add(*closed_total, profit_loss)?;
                if fill_remaining <= 0 {
                    let order = orders
                        .get_mut(order_index)
                        .ok_or(MergeError::InvalidPortfolioValue)?;
                    order.capital_after_close = Some(fixed_to_f64(capital));
                    order.profit_loss = fixed_to_f64(*closed_total);
                }
            }
            PortfolioEventKind::CashFlow(order_index, flow_index) => {
                let factor = *allocation_factors
                    .get(order_index)
                    .ok_or(MergeError::InvalidPortfolioValue)?;
                let Some(fields) = cash_flows
                    .get_mut(flow_index)
                    .and_then(Value::as_object_mut)
                else {
                    return Err(MergeError::InvalidPortfolioValue);
                };
                scale_quantity_json_field(fields, "quantity", factor)?;
                let amount = scale_money_json_field(fields, "amount", factor)?;
                capital = checked_add(capital, amount)?;
            }
        }
    }

    for (order, (factor, allocated_risk)) in orders
        .iter_mut()
        .zip(allocation_factors.iter().zip(&allocated_risks))
    {
        let factor = *factor;
        order.portfolio_allocation_factor = Some(fixed_to_f64(factor));
        order.portfolio_requested_risk_amount = Some(order.requested_risk_amount);
        order.portfolio_allocated_risk_amount = Some(fixed_to_f64(*allocated_risk));
        order.portfolio_entry_rejected = Some(factor == 0);
        order.portfolio_rejection_reason =
            (factor == 0).then(|| "insufficient_portfolio_capital".to_string());
        scale_order(order, factor)?;
        order.risk_amount = fixed_to_f64(*allocated_risk);
        let exit_profit_loss = order.exit_fills.iter().try_fold(0_i64, |total, fill| {
            let amount = money_raw(fill.profit_loss.ok_or(MergeError::InvalidPortfolioValue)?)?;
            checked_add(total, amount)
        })?;
        let entry_costs = order.entry_fills.iter().try_fold(0_i64, |total, fill| {
            checked_add(total, sum_trade_costs(&fill.trade_costs)?)
        })?;
        order.realized_profit_loss = fixed_to_f64(
            exit_profit_loss
                .checked_sub(entry_costs)
                .ok_or(MergeError::InvalidPortfolioValue)?,
        );
        order.profit_loss = order.realized_profit_loss;
        if factor == 0 {
            if let Some(fill) = order.entry_fills.first_mut() {
                fill.status = "rejected".to_string();
            }
        }
    }
    Ok(())
}

fn scale_order(order: &mut OrderRecord, factor: i64) -> Result<(), MergeError> {
    for quantity in [
        &mut order.strategy_quantity,
        &mut order.position_size,
        &mut order.requested_position_size,
        &mut order.remaining_entry_quantity,
        &mut order.remaining_position_size,
        &mut order.closed_position_size,
        &mut order.cancelled_entry_quantity,
        &mut order.cancelled_exit_quantity,
    ] {
        *quantity = scale_quantity(*quantity, factor)?;
    }
    order.risk_amount = scale_money(order.risk_amount, factor)?;
    order.profit_loss = scale_money(order.profit_loss, factor)?;
    order.realized_profit_loss = scale_money(order.realized_profit_loss, factor)?;
    scale_trade_costs(&mut order.trade_costs, factor)?;
    for fill in order.entry_fills.iter_mut().chain(&mut order.exit_fills) {
        fill.quantity = scale_quantity(fill.quantity, factor)?;
        fill.requested_quantity = scale_quantity(fill.requested_quantity, factor)?;
        fill.remaining_quantity = scale_quantity(fill.remaining_quantity, factor)?;
        fill.gross_profit_loss = fill
            .gross_profit_loss
            .map(|value| scale_money(value, factor))
            .transpose()?;
        fill.profit_loss = fill
            .profit_loss
            .map(|value| scale_money(value, factor))
            .transpose()?;
        scale_trade_costs(&mut fill.trade_costs, factor)?;
    }
    Ok(())
}

fn scale_trade_costs(value: &mut Value, factor: i64) -> Result<(), MergeError> {
    let Some(fields) = value.as_object_mut() else {
        return Err(MergeError::InvalidPortfolioValue);
    };
    for amount in fields.values_mut() {
        let number = amount.as_f64().ok_or(MergeError::InvalidPortfolioValue)?;
        *amount = Value::from(scale_money(number, factor)?);
    }
    Ok(())
}

fn scale_money_json_field(
    fields: &mut serde_json::Map<String, Value>,
    key: &str,
    factor: i64,
) -> Result<i64, MergeError> {
    let Some(value) = fields.get(key).and_then(Value::as_f64) else {
        return Err(MergeError::InvalidPortfolioValue);
    };
    let raw = multiply_ratio(money_raw(value)?, factor)?;
    fields.insert(key.to_string(), Value::from(fixed_to_f64(raw)));
    Ok(raw)
}

fn scale_quantity_json_field(
    fields: &mut serde_json::Map<String, Value>,
    key: &str,
    factor: i64,
) -> Result<i64, MergeError> {
    let Some(value) = fields.get(key).and_then(Value::as_f64) else {
        return Err(MergeError::InvalidPortfolioValue);
    };
    let raw = multiply_ratio(quantity_raw(value)?, factor)?;
    fields.insert(key.to_string(), Value::from(fixed_to_f64(raw)));
    Ok(raw)
}

fn sum_trade_costs(value: &Value) -> Result<i64, MergeError> {
    let fields = value.as_object().ok_or(MergeError::InvalidPortfolioValue)?;
    fields.values().try_fold(0_i64, |total, amount| {
        let amount = amount.as_f64().ok_or(MergeError::InvalidPortfolioValue)?;
        checked_add(total, money_raw(amount)?)
    })
}

fn money_raw(value: f64) -> Result<i64, MergeError> {
    Money::from_f64(value)
        .map(Money::raw)
        .map_err(|_| MergeError::InvalidPortfolioValue)
}

fn quantity_raw(value: f64) -> Result<i64, MergeError> {
    Quantity::from_f64(value)
        .map(Quantity::raw)
        .map_err(|_| MergeError::InvalidPortfolioValue)
}

fn scale_money(value: f64, factor: i64) -> Result<f64, MergeError> {
    let scaled = multiply_ratio(money_raw(value)?, factor)?;
    Ok(fixed_to_f64(scaled))
}

fn scale_quantity(value: f64, factor: i64) -> Result<f64, MergeError> {
    let scaled = multiply_ratio(quantity_raw(value)?, factor)?;
    Ok(fixed_to_f64(scaled))
}

fn checked_add(left: i64, right: i64) -> Result<i64, MergeError> {
    left.checked_add(right)
        .ok_or(MergeError::InvalidPortfolioValue)
}

fn multiply_ratio(value: i64, ratio: i64) -> Result<i64, MergeError> {
    let product = i128::from(value)
        .checked_mul(i128::from(ratio))
        .ok_or(MergeError::InvalidPortfolioValue)?;
    let divisor = i128::from(SCALE);
    let mut quotient = product
        .checked_div(divisor)
        .ok_or(MergeError::InvalidPortfolioValue)?;
    let remainder = product
        .checked_rem(divisor)
        .ok_or(MergeError::InvalidPortfolioValue)?;
    if remainder
        .checked_abs()
        .and_then(|value| value.checked_mul(2))
        .ok_or(MergeError::InvalidPortfolioValue)?
        >= divisor
    {
        quotient = quotient
            .checked_add(if product < 0 { -1 } else { 1 })
            .ok_or(MergeError::InvalidPortfolioValue)?;
    }
    i64::try_from(quotient).map_err(|_| MergeError::InvalidPortfolioValue)
}

fn scale_by_ratio(value: i64, numerator: i64, denominator: i64) -> Result<i64, MergeError> {
    if denominator <= 0 {
        return Err(MergeError::InvalidPortfolioValue);
    }
    let scaled = i128::from(value)
        .checked_mul(i128::from(numerator))
        .ok_or(MergeError::InvalidPortfolioValue)?
        .checked_div(i128::from(denominator))
        .ok_or(MergeError::InvalidPortfolioValue)?;
    i64::try_from(scaled).map_err(|_| MergeError::InvalidPortfolioValue)
}

fn fixed_ratio(numerator: i64, denominator: i64) -> Result<i64, MergeError> {
    if denominator <= 0 {
        return Err(MergeError::InvalidPortfolioValue);
    }
    let ratio = i128::from(numerator)
        .checked_mul(i128::from(SCALE))
        .ok_or(MergeError::InvalidPortfolioValue)?
        .checked_div(i128::from(denominator))
        .ok_or(MergeError::InvalidPortfolioValue)?;
    i64::try_from(ratio).map_err(|_| MergeError::InvalidPortfolioValue)
}

#[allow(
    clippy::cast_precision_loss,
    reason = "presentation boundary: fixed-point result to f64"
)]
fn fixed_to_f64(raw: i64) -> f64 {
    raw as f64 / SCALE as f64
}

#[derive(Clone, Debug)]
struct PortfolioEvent {
    timestamp: String,
    kind: PortfolioEventKind,
}

#[derive(Clone, Debug)]
enum PortfolioEventKind {
    Exit(usize, usize),
    CashFlow(usize, usize),
    Entry(usize),
}

impl PortfolioEventKind {
    fn priority(&self) -> u8 {
        match self {
            Self::Exit(_, _) => 0,
            Self::CashFlow(_, _) => 1,
            Self::Entry(_) => 2,
        }
    }

    fn order_index(&self) -> usize {
        match self {
            Self::Exit(order_index, _)
            | Self::CashFlow(order_index, _)
            | Self::Entry(order_index) => *order_index,
        }
    }
}

#[cfg(test)]
#[allow(clippy::expect_used)]
mod tests {
    use super::{WorkerRange, merge_worker_results, split_worker_ranges};
    use crate::process::run_backtest_runtime::{
        BacktestRuntimeResult, DecisionCandle, DecisionRecord, FillRecord, OrderRecord,
    };
    use crate::repo::market_data_snapshot::{Candle, MarketDataSnapshot, Money, Price, Quantity};

    fn snapshot(timestamps: &[&str]) -> MarketDataSnapshot {
        MarketDataSnapshot {
            market_pair_id: 1,
            base: "AAA".to_string(),
            quote: "BBB".to_string(),
            timeframe_name: "1h".to_string(),
            quantity_unit: "units".to_string(),
            contract_size: 1,
            tick_size: Price(1),
            tick_value: Money(1),
            minimum_quantity: Quantity(1),
            quantity_step: Quantity(1),
            initial_margin_rate: 0,
            candles: timestamps
                .iter()
                .enumerate()
                .map(|(index, timestamp)| Candle {
                    id: index as u64 + 1,
                    timestamp: (*timestamp).to_string(),
                    timestamp_micros: index as i64,
                    open: None,
                    close: None,
                    high: None,
                    low: None,
                    bid_open: None,
                    bid_high: None,
                    bid_low: None,
                    bid_close: None,
                    ask_open: None,
                    ask_high: None,
                    ask_low: None,
                    ask_close: None,
                    volume: None,
                    volume_type: crate::repo::market_data_snapshot::VolumeType::None,
                })
                .collect(),
            cash_flows: Vec::new(),
            strategy_cash_flows: Vec::new(),
            related_pairs: Vec::new(),
            fundamental_observations: Vec::new(),
            news_items: Vec::new(),
        }
    }

    #[test]
    fn split_worker_ranges_preserves_unique_timestamp_groups_and_balances_work() {
        let snapshot = snapshot(&[
            "2026-01-01 00:00:00",
            "2026-01-01 00:00:00",
            "2026-01-01 01:00:00",
            "2026-01-01 02:00:00",
            "2026-01-01 03:00:00",
        ]);
        let ranges =
            split_worker_ranges(&snapshot, "2026-01-01 00:00:00", "2026-01-01 03:00:00", 2)
                .expect("valid candle range splits");
        assert_eq!(
            ranges,
            vec![
                super::WorkerRange {
                    from: "2026-01-01 00:00:00".to_string(),
                    to: "2026-01-01 01:00:00".to_string(),
                    from_micros: 0,
                    to_micros: 2,
                    candle_count: 3,
                },
                super::WorkerRange {
                    from: "2026-01-01 02:00:00".to_string(),
                    to: "2026-01-01 03:00:00".to_string(),
                    from_micros: 3,
                    to_micros: 4,
                    candle_count: 2,
                }
            ]
        );
    }

    fn decision(timestamp: &str) -> DecisionRecord {
        DecisionRecord {
            candle: DecisionCandle {
                id: 1,
                pair_id: 1,
                timeframe_type_id: 1,
                price_date: timestamp.to_string(),
                open: 100.0,
                high: 100.0,
                low: 100.0,
                close: 100.0,
                mid_low: 100.0,
                midpoint: 100.0,
                mid_high: 100.0,
                source_high: 100.0,
                source_low: 100.0,
                bid_open: None,
                bid_high: None,
                bid_low: None,
                bid_close: None,
                bid_mid_low: None,
                bid_midpoint: None,
                bid_mid_high: None,
                ask_open: None,
                ask_high: None,
                ask_low: None,
                ask_close: None,
                ask_mid_low: None,
                ask_midpoint: None,
                ask_mid_high: None,
                volume: None,
                volume_type: "none".to_string(),
                intrabar_phase: "open".to_string(),
            },
            result: true,
            signal: "long".to_string(),
            quantity: Some(2.0),
            quantity_unit: "units".to_string(),
            stop_loss: Some(90.0),
            take_profit: Some(120.0),
            entry_order_status: "filled".to_string(),
            entry_limit_price: None,
            entry_rejection_reason: None,
        }
    }

    fn worker_result(
        timestamp: &str,
        exit_timestamp: &str,
        order_id: u64,
        profit_loss: f64,
    ) -> BacktestRuntimeResult {
        let entry_fill = FillRecord {
            quantity: 2.0,
            price: 100.0,
            date: timestamp.to_string(),
            source: "open".to_string(),
            requested_quantity: 2.0,
            remaining_quantity: 0.0,
            fill_ratio: 1.0,
            status: "filled".to_string(),
            trade_costs: serde_json::json!({}),
            gross_profit_loss: None,
            profit_loss: None,
            capital_after: None,
            reason: None,
        };
        let exit_fill = FillRecord {
            quantity: 2.0,
            price: 120.0,
            date: exit_timestamp.to_string(),
            source: "take_profit".to_string(),
            requested_quantity: 2.0,
            remaining_quantity: 0.0,
            fill_ratio: 1.0,
            status: "filled".to_string(),
            trade_costs: serde_json::json!({}),
            gross_profit_loss: Some(profit_loss),
            profit_loss: Some(profit_loss),
            capital_after: Some(100.0 + profit_loss),
            reason: Some("take_profit".to_string()),
        };
        let order = OrderRecord {
            id: order_id,
            entry_decision_index: 0,
            signal: "long".to_string(),
            open_date: timestamp.to_string(),
            close_date: Some(exit_timestamp.to_string()),
            entry_price: 100.0,
            entry_price_source: "open".to_string(),
            stop_loss: Some(90.0),
            take_profit: Some(120.0),
            close_reason: Some("take_profit".to_string()),
            close_price: Some(120.0),
            strategy_quantity: 2.0,
            quantity_unit: "units".to_string(),
            quantity_multiplier: 1.0,
            pnl_multiplier: 1.0,
            closest_to_stop_loss: None,
            closest_to_take_profit: None,
            adverse_extreme: None,
            favorable_extreme: None,
            entry_spread: None,
            minimum_spread: None,
            maximum_spread: None,
            has_observed_spread: None,
            risk_amount: 80.0,
            requested_risk_amount: 80.0,
            position_size: 2.0,
            requested_position_size: 2.0,
            remaining_entry_quantity: 0.0,
            remaining_position_size: 0.0,
            closed_position_size: 2.0,
            cancelled_entry_quantity: 0.0,
            cancelled_exit_quantity: 0.0,
            entry_fills: vec![entry_fill],
            exit_fills: vec![exit_fill],
            trade_costs: serde_json::json!({}),
            realized_profit_loss: profit_loss,
            capital_at_open: 100.0,
            profit_loss,
            capital_after_close: Some(100.0 + profit_loss),
            portfolio_allocation_factor: None,
            portfolio_requested_risk_amount: None,
            portfolio_allocated_risk_amount: None,
            portfolio_entry_rejected: None,
            portfolio_rejection_reason: None,
        };
        BacktestRuntimeResult {
            initial_capital: 100.0,
            ending_capital: 100.0 + profit_loss,
            gross_realized_profit_loss: profit_loss,
            realized_profit_loss: profit_loss,
            total_trade_costs: 0.0,
            cash_flow_total: 0.0,
            evaluated_candle_count: 1,
            cash_flows: Vec::new(),
            results: vec![decision(timestamp)],
            order_history: vec![order],
        }
    }

    #[test]
    fn merge_scales_later_worker_risk_and_rebuilds_shared_capital() {
        let first = "2026-01-01 00:00:00";
        let second = "2026-01-01 01:00:00";
        let first_exit = "2026-01-01 02:00:00";
        let second_exit = "2026-01-01 03:00:00";
        let result = merge_worker_results(
            vec![
                (
                    WorkerRange {
                        from: first.to_string(),
                        to: first.to_string(),
                        from_micros: 1,
                        to_micros: 1,
                        candle_count: 1,
                    },
                    worker_result(first, first_exit, 1, 0.0),
                ),
                (
                    WorkerRange {
                        from: second.to_string(),
                        to: second.to_string(),
                        from_micros: 2,
                        to_micros: 2,
                        candle_count: 1,
                    },
                    worker_result(second, second_exit, 1, 40.0),
                ),
            ],
            100.0,
        )
        .expect("worker results synchronize");

        assert_eq!(result.order_history.len(), 2);
        assert_eq!(result.evaluated_candle_count, 2);
        assert_eq!(
            result
                .order_history
                .first()
                .and_then(|order| order.portfolio_allocation_factor),
            Some(1.0)
        );
        let second_order = result
            .order_history
            .get(1)
            .expect("second worker order is merged");
        assert_eq!(second_order.portfolio_allocation_factor, Some(0.25));
        assert_eq!(second_order.position_size, 0.5);
        assert_eq!(second_order.risk_amount, 20.0);
        assert_eq!(
            second_order.exit_fills.first().map(|fill| fill.quantity),
            Some(0.5)
        );
        assert_eq!(
            second_order
                .exit_fills
                .first()
                .and_then(|fill| fill.profit_loss),
            Some(10.0)
        );
        assert_eq!(result.ending_capital, 110.0);
        assert_eq!(result.realized_profit_loss, 10.0);
    }
}
