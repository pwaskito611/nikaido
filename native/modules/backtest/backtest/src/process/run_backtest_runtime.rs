//! Executes a database backtest against a loaded market-data snapshot.

use chrono::{Datelike, NaiveDateTime, Timelike};
use serde::{Deserialize, Serialize};

use crate::process::strategy::{
    PreviousCandle, StrategyDecision, StrategyError, StrategyState, evaluate_strategy,
};
use crate::repo::market_data_snapshot::{Candle, MarketDataSnapshot, Price as SnapshotPrice};
use numerical::fixed_point::{Money, Price, Quantity, multiply};

const SCALE: i64 = numerical::fixed_point::SCALE;
const EVENT_COUNT: usize = 7;
const PHASE_OPEN: i32 = 0;
const PHASE_LOW: i32 = 1;
const PHASE_MID_LOW: i32 = 2;
const PHASE_MIDPOINT: i32 = 3;
const PHASE_MID_HIGH: i32 = 4;
const PHASE_HIGH: i32 = 5;
const PHASE_CLOSE: i32 = 6;

#[derive(Clone, Debug)]
pub struct BacktestRuntimeConfig {
    pub from_timestamp_micros: i64,
    pub to_timestamp_micros: i64,
    pub manage_open_orders_until_timestamp_micros: i64,
    pub warmup_lookback: usize,
    pub active_from_minute: i32,
    pub active_until_minute: i32,
    pub excluded_weekdays_mask: u8,
    pub initial_capital: Money,
    pub quantity_step: Quantity,
    pub minimum_quantity: Quantity,
    pub quantity_multiplier: i64,
    pub pnl_per_price_unit: i64,
    pub initial_margin_rate: i64,
    pub partial_fill_enabled: bool,
    pub partial_fill_mode: PartialFillMode,
    pub partial_fill_ratio: f64,
    pub max_participation_rate: f64,
    pub cancel_unfilled_orders: bool,
    pub slippage: SlippageConfig,
    pub trade_costs_enabled: bool,
    pub trade_costs: [TradeCostSetting; 7],
    pub include_cash_flows: bool,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum PartialFillMode {
    Fixed,
    Volume,
}

#[derive(Clone, Copy, Debug)]
pub struct SlippageConfig {
    pub enabled: bool,
    pub mode: SlippageMode,
    pub direction: SlippageDirection,
    pub distribution: SlippageDistribution,
    pub pip_size: f64,
    pub fixed_pips: f64,
    pub minimum_pips: f64,
    pub maximum_pips: f64,
    pub mean_pips: f64,
    pub standard_deviation_pips: f64,
    pub base_pips: f64,
    pub volatility_factor: f64,
    pub volume_impact_factor: f64,
    pub spread_factor: f64,
    pub random_seed: u32,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum SlippageMode {
    Fixed,
    Dynamic,
    Random,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum SlippageDirection {
    AdverseOnly,
    Random,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum SlippageDistribution {
    Uniform,
    Normal,
}

#[derive(Clone, Copy, Debug, Default)]
pub struct TradeCostSetting {
    pub enabled: bool,
    pub method: u8,
    pub rate: f64,
    pub applies_to: u8,
}

#[derive(Debug, PartialEq, Eq)]
pub enum RuntimeError {
    InvalidConfiguration(&'static str),
    InvalidMarketData(&'static str),
    InsufficientMargin,
    NumericOverflow(&'static str),
    UnsupportedExecutionFeature(&'static str),
    Strategy(StrategyError),
}

impl RuntimeError {
    pub fn kind(&self) -> &'static str {
        match self {
            Self::InvalidConfiguration(_) => "invalid_configuration",
            Self::InvalidMarketData(_) => "invalid_market_data",
            Self::InsufficientMargin => "insufficient_margin",
            Self::NumericOverflow(_) => "overflow",
            Self::UnsupportedExecutionFeature(_) => "unsupported_value",
            Self::Strategy(_) => "strategy_failure",
        }
    }

    pub fn message(&self) -> &'static str {
        match self {
            Self::InvalidConfiguration(message)
            | Self::InvalidMarketData(message)
            | Self::NumericOverflow(message)
            | Self::UnsupportedExecutionFeature(message) => message,
            Self::InsufficientMargin => "The requested entry exceeds available capital.",
            Self::Strategy(_) => "The built-in strategy could not evaluate the event.",
        }
    }
}

#[derive(Clone, Debug, Deserialize, Serialize)]
pub struct BacktestRuntimeResult {
    pub initial_capital: f64,
    pub ending_capital: f64,
    pub gross_realized_profit_loss: f64,
    pub realized_profit_loss: f64,
    pub total_trade_costs: f64,
    pub cash_flow_total: f64,
    #[serde(default)]
    pub evaluated_candle_count: u64,
    pub cash_flows: Vec<serde_json::Value>,
    pub results: Vec<DecisionRecord>,
    pub order_history: Vec<OrderRecord>,
}

#[derive(Clone, Debug, Deserialize, Serialize)]
pub struct DecisionRecord {
    pub candle: DecisionCandle,
    pub result: bool,
    pub signal: String,
    pub quantity: Option<f64>,
    pub quantity_unit: String,
    pub stop_loss: Option<f64>,
    pub take_profit: Option<f64>,
    pub entry_order_status: String,
    pub entry_limit_price: Option<f64>,
    pub entry_rejection_reason: Option<String>,
}

#[derive(Clone, Debug, Deserialize, Serialize)]
pub struct DecisionCandle {
    pub id: u64,
    pub pair_id: u64,
    pub timeframe_type_id: u64,
    pub price_date: String,
    pub open: f64,
    pub high: f64,
    pub low: f64,
    pub close: f64,
    pub mid_low: f64,
    pub midpoint: f64,
    pub mid_high: f64,
    pub source_high: f64,
    pub source_low: f64,
    pub bid_open: Option<f64>,
    pub bid_high: Option<f64>,
    pub bid_low: Option<f64>,
    pub bid_close: Option<f64>,
    pub bid_mid_low: Option<f64>,
    pub bid_midpoint: Option<f64>,
    pub bid_mid_high: Option<f64>,
    pub ask_open: Option<f64>,
    pub ask_high: Option<f64>,
    pub ask_low: Option<f64>,
    pub ask_close: Option<f64>,
    pub ask_mid_low: Option<f64>,
    pub ask_midpoint: Option<f64>,
    pub ask_mid_high: Option<f64>,
    pub volume: Option<f64>,
    pub volume_type: String,
    pub intrabar_phase: String,
}

#[derive(Clone, Debug, Deserialize, Serialize)]
pub struct OrderRecord {
    pub id: u64,
    #[serde(default, rename = "_entry_decision_index")]
    pub(crate) entry_decision_index: usize,
    pub signal: String,
    pub open_date: String,
    pub close_date: Option<String>,
    pub entry_price: f64,
    pub entry_price_source: String,
    pub stop_loss: Option<f64>,
    pub take_profit: Option<f64>,
    pub close_reason: Option<String>,
    pub close_price: Option<f64>,
    pub strategy_quantity: f64,
    pub quantity_unit: String,
    pub quantity_multiplier: f64,
    pub pnl_multiplier: f64,
    pub closest_to_stop_loss: Option<serde_json::Value>,
    pub closest_to_take_profit: Option<serde_json::Value>,
    pub adverse_extreme: Option<serde_json::Value>,
    pub favorable_extreme: Option<serde_json::Value>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub entry_spread: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub minimum_spread: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub maximum_spread: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub has_observed_spread: Option<bool>,
    pub risk_amount: f64,
    pub requested_risk_amount: f64,
    pub position_size: f64,
    pub requested_position_size: f64,
    pub remaining_entry_quantity: f64,
    pub remaining_position_size: f64,
    pub closed_position_size: f64,
    pub cancelled_entry_quantity: f64,
    pub cancelled_exit_quantity: f64,
    pub entry_fills: Vec<FillRecord>,
    pub exit_fills: Vec<FillRecord>,
    pub trade_costs: serde_json::Value,
    pub realized_profit_loss: f64,
    pub capital_at_open: f64,
    pub profit_loss: f64,
    pub capital_after_close: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub portfolio_allocation_factor: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub portfolio_requested_risk_amount: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub portfolio_allocated_risk_amount: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub portfolio_entry_rejected: Option<bool>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub portfolio_rejection_reason: Option<String>,
}

#[derive(Clone, Debug, Deserialize, Serialize)]
pub struct FillRecord {
    pub quantity: f64,
    pub price: f64,
    pub date: String,
    pub source: String,
    pub requested_quantity: f64,
    pub remaining_quantity: f64,
    pub fill_ratio: f64,
    pub status: String,
    pub trade_costs: serde_json::Value,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub gross_profit_loss: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub profit_loss: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub capital_after: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub reason: Option<String>,
}

#[derive(Clone, Copy)]
struct IntrabarPoint {
    phase: i32,
    mid: i64,
    open: i64,
    high: i64,
    low: i64,
    close: i64,
    mid_low: i64,
    midpoint: i64,
    mid_high: i64,
    bid: Option<i64>,
    ask: Option<i64>,
    bid_mid_low: Option<i64>,
    bid_midpoint: Option<i64>,
    bid_mid_high: Option<i64>,
    ask_mid_low: Option<i64>,
    ask_midpoint: Option<i64>,
    ask_mid_high: Option<i64>,
    source_high: i64,
    source_low: i64,
    volume: Option<i64>,
    volume_type: crate::repo::market_data_snapshot::VolumeType,
}

struct OpenPosition {
    order_index: usize,
    signal: i32,
    entry_price: i64,
    stop_loss: Option<i64>,
    take_profit: Option<i64>,
    position_size: i64,
    requested_position_size: i64,
    remaining_entry_quantity: i64,
    remaining_position_size: i64,
    closed_position_size: i64,
    pnl_multiplier: i64,
    pending_exit: Option<(&'static str, i64)>,
    entry_decision_index: usize,
    charged_entry_costs: [bool; 5],
    charged_exit_costs: [bool; 5],
    entry_lots: Vec<EntryLot>,
    observations: OrderObservations,
}

#[derive(Default)]
struct OrderObservations {
    closest_to_stop_loss: Option<PriceObservation>,
    closest_to_take_profit: Option<PriceObservation>,
    adverse_extreme: Option<PriceObservation>,
    favorable_extreme: Option<PriceObservation>,
    entry_spread_weighted: i128,
    entry_spread_quantity: i64,
    minimum_spread: Option<i64>,
    maximum_spread: Option<i64>,
    has_observed_spread: bool,
}

struct PriceObservation {
    price: i64,
    timestamp: String,
    source: &'static str,
}

struct EntryLot {
    quantity: i64,
    price: i64,
    timestamp_micros: i64,
}

enum EntryCreationOutcome {
    Open(Box<OpenPosition>),
    Rejected(&'static str),
}

/// Run a database backtest using the configured execution semantics.
pub fn run_backtest_runtime(
    snapshot: &MarketDataSnapshot,
    config: &BacktestRuntimeConfig,
    timeframe_type_id: u64,
) -> Result<BacktestRuntimeResult, RuntimeError> {
    // ── Phase 1: VALIDATE ──
    validate_config(config)?;
    if snapshot.candles.is_empty() {
        return Err(RuntimeError::InvalidMarketData(
            "No candles were found within the selected date range.",
        ));
    }

    // ── Phase 2: PREPARE ──
    let mut capital = config.initial_capital;
    let mut orders: Vec<OrderRecord> = Vec::new();
    let mut decisions = Vec::new();
    let mut evaluated_candle_count = 0_u64;
    let mut position: Option<OpenPosition> = None;
    let mut gross_realized_profit_loss = Money::ZERO;
    let mut total_trade_costs = Money::ZERO;
    let mut cash_flow_total = Money::ZERO;
    let mut cash_flows = Vec::new();
    let mut processed_cash_flows = vec![false; snapshot.cash_flows.len()];
    let first_range_index = snapshot
        .candles
        .iter()
        .position(|candle| {
            candle.timestamp_micros >= config.from_timestamp_micros
                && candle.timestamp_micros <= config.to_timestamp_micros
        })
        .ok_or(RuntimeError::InvalidMarketData(
            "No candles were found within the selected date range.",
        ))?;
    let simulation_start_index = first_range_index.saturating_sub(config.warmup_lookback);
    let mut strategy = StrategyState::default();
    let mut random_state = if config.slippage.random_seed == 0 {
        1
    } else {
        config.slippage.random_seed
    };

    // ── Phase 3: EXECUTE ──
    'candles: for (candle_index, candle) in snapshot
        .candles
        .iter()
        .enumerate()
        .skip(simulation_start_index)
    {
        if candle.timestamp_micros > config.to_timestamp_micros && position.is_none() {
            break;
        }
        if candle.timestamp_micros > config.manage_open_orders_until_timestamp_micros {
            break;
        }
        let points = build_intrabar_points(candle)?;
        evaluated_candle_count = evaluated_candle_count
            .checked_add(1)
            .ok_or(RuntimeError::NumericOverflow("evaluated candle count"))?;
        let active = event_is_active(candle, config)?;
        for point in points {
            let (previous_low, previous_high, previous_bid_low, previous_ask_high) =
                previous_candle_prices(snapshot, candle_index);
            let strategy_decision = evaluate_strategy(
                &mut strategy,
                point.phase,
                &candle.timestamp,
                point.mid,
                point.bid.unwrap_or(point.mid),
                point.ask.unwrap_or(point.mid),
                PreviousCandle {
                    low: previous_low,
                    high: previous_high,
                    bid_low: previous_bid_low,
                    ask_high: previous_ask_high,
                },
                &[],
                capital.raw(),
                config.pnl_per_price_unit,
            )
            .map_err(RuntimeError::Strategy)?;
            let after_range = candle.timestamp_micros >= config.from_timestamp_micros
                && candle.timestamp_micros <= config.to_timestamp_micros;
            let can_trade = active && after_range;
            let mut decision = (strategy_decision.signal != 0).then(|| {
                make_decision_record(
                    snapshot,
                    timeframe_type_id,
                    candle,
                    point,
                    strategy_decision,
                    "none",
                )
            });

            let is_managing_position = after_range
                || (candle.timestamp_micros <= config.manage_open_orders_until_timestamp_micros
                    && position.is_some());
            if is_managing_position {
                process_cash_flows(
                    snapshot,
                    config,
                    candle,
                    position.as_ref(),
                    &mut processed_cash_flows,
                    &mut capital,
                    &mut cash_flow_total,
                    &mut cash_flows,
                )?;
            }

            let had_open_order = position.is_some();
            if is_managing_position {
                let mut capacity = event_capacity(point, config)?;
                let mut clear_position = false;
                if let Some(open) = position.as_mut() {
                    if open.remaining_entry_quantity > 0
                        && config.partial_fill_enabled
                        && (config.partial_fill_mode == PartialFillMode::Volume
                            || point.phase == PHASE_OPEN)
                    {
                        let requested = open.requested_position_size;
                        let remaining = open.remaining_entry_quantity;
                        let fill =
                            calculate_fill_quantity(requested, remaining, config, &mut capacity)?;
                        if fill > 0 {
                            if fill < minimum_position_quantity(config)? {
                                reject_pending_entry(
                                    open,
                                    &mut orders,
                                    &mut decisions,
                                    "partial_fill_below_minimum",
                                )?;
                            } else {
                                let reference = if open.signal == 1 {
                                    point.ask.unwrap_or(point.mid)
                                } else {
                                    point.bid.unwrap_or(point.mid)
                                };
                                add_entry_fill(
                                    open,
                                    &mut orders,
                                    config,
                                    candle,
                                    point,
                                    fill,
                                    reference,
                                    None,
                                    &mut capital,
                                    &mut total_trade_costs,
                                    &mut random_state,
                                )?;
                            }
                        }
                    }
                    if open.remaining_position_size > 0 {
                        observe_position_price(open, candle, point)?;
                    }
                    if point.phase == PHASE_CLOSE
                        && config.cancel_unfilled_orders
                        && open.remaining_entry_quantity > 0
                    {
                        let cancelled = open.remaining_entry_quantity;
                        open.remaining_entry_quantity = 0;
                        let order = orders.get_mut(open.order_index).ok_or(
                            RuntimeError::InvalidMarketData("Open order index is invalid."),
                        )?;
                        order.cancelled_entry_quantity = fixed_to_f64(cancelled);
                        order.remaining_entry_quantity = 0.0;
                    }
                    let was_pending = open.pending_exit.is_some();
                    let detected_exit = open
                        .pending_exit
                        .map(|(reason, requested)| (reason, requested, None))
                        .or_else(|| {
                            (open.remaining_position_size > 0)
                                .then(|| determine_exit(open, point, strategy_decision.signal))
                                .flatten()
                                .map(|(reason, price)| {
                                    (reason, open.remaining_position_size, Some(price))
                                })
                        });
                    if let Some((reason, requested_exit, trigger_price)) = detected_exit {
                        if open.pending_exit.is_none() {
                            open.pending_exit = Some((reason, requested_exit));
                        }
                        if !config.partial_fill_enabled
                            || config.partial_fill_mode == PartialFillMode::Volume
                            || !was_pending
                            || point.phase == PHASE_OPEN
                        {
                            let fill = calculate_fill_quantity(
                                requested_exit,
                                open.remaining_position_size,
                                config,
                                &mut capacity,
                            )?;
                            if fill > 0 {
                                let exit_price = trigger_price.unwrap_or_else(|| {
                                    if open.signal == 1 {
                                        point.bid.unwrap_or(point.mid)
                                    } else {
                                        point.ask.unwrap_or(point.mid)
                                    }
                                });
                                add_exit_fill(
                                    open,
                                    &mut orders,
                                    config,
                                    candle,
                                    point,
                                    fill,
                                    requested_exit,
                                    exit_price,
                                    reason,
                                    &mut capital,
                                    &mut total_trade_costs,
                                    &mut gross_realized_profit_loss,
                                    &mut random_state,
                                )?;
                            }
                        }
                        if open.remaining_position_size == 0 {
                            clear_position = true;
                        } else if config.cancel_unfilled_orders {
                            let order = orders.get_mut(open.order_index).ok_or(
                                RuntimeError::InvalidMarketData("Open order index is invalid."),
                            )?;
                            order.cancelled_exit_quantity = fixed_to_f64(
                                Money::from_f64(order.cancelled_exit_quantity)
                                    .and_then(|cancelled| {
                                        cancelled.checked_add(Money::from_raw(
                                            open.remaining_position_size,
                                        ))
                                    })
                                    .map_err(|_| {
                                        RuntimeError::NumericOverflow("cancelled exit quantity")
                                    })?
                                    .raw(),
                            );
                            open.pending_exit = None;
                        }
                    }
                    if open.remaining_entry_quantity == 0 && open.remaining_position_size == 0 {
                        clear_position = true;
                    }
                }
                if clear_position {
                    if let Some(closed_position) = position.take() {
                        persist_position_observations(&closed_position, &mut orders)?;
                    }
                }

                if can_trade
                    && !had_open_order
                    && position.is_none()
                    && matches!(strategy_decision.signal, 1 | 2)
                {
                    match create_entry(
                        snapshot,
                        config,
                        candle,
                        point,
                        strategy_decision,
                        &mut capital,
                        &mut orders,
                        &mut total_trade_costs,
                        &mut random_state,
                    ) {
                        Ok(EntryCreationOutcome::Open(mut open)) => {
                            let order = orders.last_mut().ok_or(
                                RuntimeError::InvalidMarketData("Entry order was not recorded."),
                            )?;
                            let decision_index = decisions.len();
                            order.entry_decision_index = decision_index;
                            open.entry_decision_index = decision_index;
                            let entry_decision =
                                decision.as_mut().ok_or(RuntimeError::InvalidMarketData(
                                    "An entry signal has no decision record.",
                                ))?;
                            entry_decision.entry_order_status =
                                if open.remaining_entry_quantity == 0 {
                                    "filled".to_string()
                                } else if open.position_size > 0 {
                                    "partial".to_string()
                                } else {
                                    "pending".to_string()
                                };
                            entry_decision.result = true;
                            position = Some(*open);
                        }
                        Ok(EntryCreationOutcome::Rejected(reason)) => {
                            if let Some(decision) = decision.as_mut() {
                                decision.entry_order_status = "rejected".to_string();
                                decision.entry_rejection_reason = Some(reason.to_string());
                            }
                        }
                        Err(RuntimeError::InsufficientMargin) => {
                            if let Some(decision) = decision.as_mut() {
                                decision.entry_order_status = "rejected".to_string();
                                decision.entry_rejection_reason =
                                    Some("insufficient_margin".to_string());
                            }
                        }
                        Err(error) => return Err(error),
                    }
                }
            }
            if let Some(decision) = decision {
                decisions.push(decision);
            }
            if candle.timestamp_micros > config.to_timestamp_micros && position.is_none() {
                break 'candles;
            }
        }
    }

    if let Some(open) = position.as_ref() {
        persist_position_observations(open, &mut orders)?;
    }

    for order in &orders {
        if let Some(decision) = decisions.get_mut(order.entry_decision_index) {
            if decision.entry_rejection_reason.is_some() {
                continue;
            }
            decision.entry_order_status = if order.remaining_entry_quantity <= 1e-12 {
                if order.cancelled_entry_quantity > 0.0 {
                    "cancelled".to_string()
                } else {
                    "filled".to_string()
                }
            } else if order.position_size > 0.0 {
                "partial".to_string()
            } else {
                "pending".to_string()
            };
        }
    }
    let realized_net = capital
        .raw()
        .checked_sub(config.initial_capital.raw())
        .and_then(|value| value.checked_sub(cash_flow_total.raw()))
        .ok_or(RuntimeError::NumericOverflow("realized profit/loss"))?;

    // ── Phase 4: OUTPUT ──
    Ok(BacktestRuntimeResult {
        initial_capital: fixed_to_f64(config.initial_capital.raw()),
        ending_capital: fixed_to_f64(capital.raw()),
        gross_realized_profit_loss: fixed_to_f64(gross_realized_profit_loss.raw()),
        realized_profit_loss: fixed_to_f64(realized_net),
        total_trade_costs: fixed_to_f64(total_trade_costs.raw()),
        cash_flow_total: fixed_to_f64(cash_flow_total.raw()),
        evaluated_candle_count,
        cash_flows,
        results: decisions,
        order_history: orders,
    })
}

fn validate_config(config: &BacktestRuntimeConfig) -> Result<(), RuntimeError> {
    // Trading ranges and fixed-point contract fields must be valid before simulation.
    if config.from_timestamp_micros > config.to_timestamp_micros
        || config.manage_open_orders_until_timestamp_micros < config.to_timestamp_micros
        || config.warmup_lookback > 100_000
        || !(0..=1439).contains(&config.active_from_minute)
        || !(0..=1439).contains(&config.active_until_minute)
        || config.initial_capital.raw() <= 0
        || config.quantity_step.raw() <= 0
        || config.minimum_quantity.raw() <= 0
        || config.quantity_multiplier <= 0
        || config.pnl_per_price_unit <= 0
        || config.initial_margin_rate < 0
        || !config.partial_fill_ratio.is_finite()
        || !(0.0..=1.0).contains(&config.partial_fill_ratio)
        || (config.partial_fill_enabled && config.partial_fill_ratio <= 0.0)
        || !config.max_participation_rate.is_finite()
        || !(0.0..=1.0).contains(&config.max_participation_rate)
        || !valid_slippage_config(config.slippage)
        || config.trade_costs.iter().enumerate().any(|(index, cost)| {
            !cost.rate.is_finite()
                || cost.rate < 0.0
                || cost.method > 3
                || cost.applies_to > 2
                || (cost.enabled
                    && ((index < 5 && cost.method > 2) || (index >= 5 && cost.method != 3)))
        })
    {
        return Err(RuntimeError::InvalidConfiguration(
            "Backtest runtime configuration contains invalid ranges or contract values.",
        ));
    }
    Ok(())
}

fn valid_slippage_config(config: SlippageConfig) -> bool {
    let non_negative = [
        config.fixed_pips,
        config.minimum_pips,
        config.maximum_pips,
        config.mean_pips,
        config.standard_deviation_pips,
        config.base_pips,
        config.volatility_factor,
        config.volume_impact_factor,
        config.spread_factor,
    ];
    config.pip_size.is_finite()
        && config.pip_size > 0.0
        && non_negative
            .iter()
            .all(|value| value.is_finite() && *value >= 0.0)
        && config.minimum_pips <= config.maximum_pips
        && (config.mode != SlippageMode::Random
            || config.distribution != SlippageDistribution::Normal
            || (config.mean_pips >= config.minimum_pips && config.mean_pips <= config.maximum_pips))
}

fn calculate_fill_quantity(
    requested: i64,
    remaining: i64,
    config: &BacktestRuntimeConfig,
    capacity: &mut Option<i64>,
) -> Result<i64, RuntimeError> {
    if requested <= 0 || remaining <= 0 {
        return Ok(0);
    }
    if !config.partial_fill_enabled {
        return Ok(requested.min(remaining));
    }
    match config.partial_fill_mode {
        PartialFillMode::Fixed => {
            let ratio = numerical::fixed_point::Quantity::from_f64(config.partial_fill_ratio)
                .map_err(|_| RuntimeError::InvalidConfiguration("Partial-fill ratio is invalid."))?
                .raw();
            let partial = multiply_ratio(requested, ratio)?;
            Ok(partial.min(remaining))
        }
        PartialFillMode::Volume => {
            let available = capacity.unwrap_or(0);
            let fill = available.min(requested).min(remaining);
            *capacity = Some(
                available
                    .checked_sub(fill)
                    .ok_or(RuntimeError::NumericOverflow("remaining volume capacity"))?,
            );
            Ok(fill)
        }
    }
}

fn event_capacity(
    point: IntrabarPoint,
    config: &BacktestRuntimeConfig,
) -> Result<Option<i64>, RuntimeError> {
    if !config.partial_fill_enabled || config.partial_fill_mode != PartialFillMode::Volume {
        return Ok(None);
    }
    let Some(volume) = point.volume else {
        return Ok(Some(0));
    };
    match point.volume_type {
        crate::repo::market_data_snapshot::VolumeType::Traded => {}
        crate::repo::market_data_snapshot::VolumeType::None => return Ok(Some(0)),
        crate::repo::market_data_snapshot::VolumeType::Tick
        | crate::repo::market_data_snapshot::VolumeType::Other => {
            return Err(RuntimeError::InvalidMarketData(
                "Volume-based fills require traded candle volume.",
            ));
        }
    }
    let rate = numerical::fixed_point::Quantity::from_f64(config.max_participation_rate)
        .map_err(|_| RuntimeError::InvalidConfiguration("Participation rate is invalid."))?
        .raw();
    Ok(Some(multiply_ratio(volume, rate)?))
}

fn next_random(state: &mut u32) -> u32 {
    let mut value = *state;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    *state = value;
    value
}

#[allow(clippy::cast_precision_loss)]
fn unit_random(state: &mut u32) -> f64 {
    f64::from(next_random(state)) / f64::from(u32::MAX)
}

fn apply_slippage(
    point: IntrabarPoint,
    reference_price: i64,
    quantity: i64,
    is_entry: bool,
    is_buy: bool,
    config: SlippageConfig,
    random_state: &mut u32,
) -> Result<i64, RuntimeError> {
    if !config.enabled || quantity <= 0 {
        return Ok(reference_price);
    }
    let quantity_f64 = fixed_to_f64(quantity);
    let pip_size = config.pip_size;
    let mut pips = config.fixed_pips;
    match config.mode {
        SlippageMode::Fixed => {}
        SlippageMode::Dynamic => {
            let volume_type = match point.volume_type {
                crate::repo::market_data_snapshot::VolumeType::Traded => {
                    crate::domain::volume_type::VolumeType::Traded
                }
                crate::repo::market_data_snapshot::VolumeType::Tick => {
                    crate::domain::volume_type::VolumeType::Tick
                }
                crate::repo::market_data_snapshot::VolumeType::Other => {
                    crate::domain::volume_type::VolumeType::Other
                }
                crate::repo::market_data_snapshot::VolumeType::None => {
                    crate::domain::volume_type::VolumeType::Unavailable
                }
            };
            pips = crate::process::calculate_dynamic_slippage::calculate_dynamic_slippage_pips(
                &crate::process::calculate_dynamic_slippage::DynamicSlippageInput {
                    filled_quantity: quantity_f64,
                    pip_size,
                    base_slippage: config.base_pips,
                    volatility_factor: config.volatility_factor,
                    volume_impact_factor: config.volume_impact_factor,
                    spread_factor: config.spread_factor,
                    maximum_slippage: config.maximum_pips,
                    is_entry,
                    source_high: fixed_to_f64(point.source_high),
                    source_low: fixed_to_f64(point.source_low),
                    volume: point.volume.map_or(0.0, fixed_to_f64),
                    volume_type,
                    bid_open: point.bid.map_or(fixed_to_f64(point.mid), fixed_to_f64),
                    ask_open: point.ask.map_or(fixed_to_f64(point.mid), fixed_to_f64),
                    bid_close: point.bid.map_or(fixed_to_f64(point.mid), fixed_to_f64),
                    ask_close: point.ask.map_or(fixed_to_f64(point.mid), fixed_to_f64),
                },
            )
            .map_err(|_| RuntimeError::InvalidMarketData("Dynamic slippage inputs are invalid."))?;
        }
        SlippageMode::Random => {
            let first = unit_random(random_state);
            let second = unit_random(random_state);
            pips = match config.distribution {
                SlippageDistribution::Uniform => {
                    config.minimum_pips + first * (config.maximum_pips - config.minimum_pips)
                }
                SlippageDistribution::Normal if config.standard_deviation_pips == 0.0 => {
                    config.mean_pips
                }
                SlippageDistribution::Normal => {
                    let sample = config.mean_pips
                        + config.standard_deviation_pips
                            * (-2.0 * first.max(f64::MIN_POSITIVE).ln()).sqrt()
                            * (2.0 * std::f64::consts::PI * second).cos();
                    sample.clamp(config.minimum_pips, config.maximum_pips)
                }
            };
        }
    }
    let adverse = match config.direction {
        SlippageDirection::AdverseOnly => true,
        SlippageDirection::Random => next_random(random_state) & 1 != 0,
    };
    let applied_buy = if adverse { is_buy } else { !is_buy };
    let direction = if applied_buy { 1.0 } else { -1.0 };
    let execution_price = fixed_to_f64(reference_price) + direction * pips * pip_size;
    let converted = numerical::fixed_point::Price::from_f64(execution_price)
        .map_err(|_| RuntimeError::NumericOverflow("slippage execution price"))?
        .raw();
    if converted <= 0 {
        return Err(RuntimeError::InvalidMarketData(
            "Slippage produced a non-positive execution price.",
        ));
    }
    Ok(converted)
}

fn trade_costs_json(values: &[Money; 7], include_zeros: bool) -> serde_json::Value {
    let names = [
        "commission",
        "exchange_fee",
        "clearing_fee",
        "regulatory_fee",
        "transaction_tax",
        "borrow_fee",
        "financing_fee",
    ];
    let mut output = serde_json::Map::new();
    for (name, value) in names.into_iter().zip(values.iter()) {
        if include_zeros || value.raw() > 0 {
            output.insert(
                name.to_string(),
                serde_json::Value::from(fixed_to_f64(value.raw())),
            );
        }
    }
    serde_json::Value::Object(output)
}

fn calculate_transaction_costs(
    config: &BacktestRuntimeConfig,
    quantity: i64,
    price: i64,
    side: u8,
    already_charged: &mut [bool; 5],
) -> Result<[Money; 7], RuntimeError> {
    let mut costs = [Money::ZERO; 7];
    if !config.trade_costs_enabled {
        return Ok(costs);
    }
    let quantity_in_contract_units = i64::try_from(
        (i128::from(quantity) * i128::from(SCALE)) / i128::from(config.quantity_multiplier),
    )
    .map_err(|_| RuntimeError::NumericOverflow("trade-cost quantity"))?;
    let value_basis = fixed_product(price, quantity, SCALE)?;
    for (index, setting) in config.trade_costs.iter().take(5).enumerate() {
        let Some(charged) = already_charged.get_mut(index) else {
            return Err(RuntimeError::InvalidConfiguration(
                "Trade-cost index is invalid.",
            ));
        };
        if !config.trade_costs_enabled
            || !setting.enabled
            || (setting.applies_to != 0 && setting.applies_to != side)
            || (setting.method == 0 && *charged)
        {
            continue;
        }
        let rate = Money::from_f64(setting.rate)
            .map_err(|_| RuntimeError::InvalidConfiguration("Trade-cost rate is invalid."))?
            .raw();
        let value = match setting.method {
            0 => rate,
            1 => multiply_ratio(value_basis, rate)? / 100,
            2 => multiply_ratio(quantity_in_contract_units, rate)?,
            _ => {
                return Err(RuntimeError::InvalidConfiguration(
                    "Transaction costs require a transaction-cost method.",
                ));
            }
        };
        let Some(output) = costs.get_mut(index) else {
            return Err(RuntimeError::InvalidConfiguration(
                "Trade-cost output index is invalid.",
            ));
        };
        *output = Money::from_raw(value);
        if setting.method == 0 {
            *charged = true;
        }
    }
    Ok(costs)
}

fn sum_costs(costs: &[Money; 7]) -> Result<Money, RuntimeError> {
    costs.iter().try_fold(Money::ZERO, |total, cost| {
        total
            .checked_add(*cost)
            .map_err(|_| RuntimeError::NumericOverflow("trade costs"))
    })
}

#[allow(clippy::too_many_arguments)]
fn process_cash_flows(
    snapshot: &MarketDataSnapshot,
    config: &BacktestRuntimeConfig,
    candle: &Candle,
    position: Option<&OpenPosition>,
    processed: &mut [bool],
    capital: &mut Money,
    total: &mut Money,
    output: &mut Vec<serde_json::Value>,
) -> Result<(), RuntimeError> {
    if !config.include_cash_flows || candle.timestamp_micros < config.from_timestamp_micros {
        return Ok(());
    }
    for (index, flow) in snapshot.cash_flows.iter().enumerate() {
        let Some(was_processed) = processed.get(index).copied() else {
            return Err(RuntimeError::InvalidMarketData(
                "Cash-flow state is invalid.",
            ));
        };
        if was_processed || flow.available_timestamp_micros > candle.timestamp_micros {
            continue;
        }
        let open_quantity = position.map_or(0, |open| open.remaining_position_size);
        let eligibility = crate::process::evaluate_cash_flow_eligibility::evaluate_cash_flow_eligibility(
            &crate::process::evaluate_cash_flow_eligibility::CashFlowEligibilityInput {
                include_cash_flows: true,
                event_type: match flow.event_type {
                    crate::repo::market_data_snapshot::CashFlowEventType::DividendAdjustment => {
                        crate::domain::cash_flow_event_type::CashFlowEventType::DividendAdjustment
                    }
                    crate::repo::market_data_snapshot::CashFlowEventType::Unknown => {
                        crate::domain::cash_flow_event_type::CashFlowEventType::Other
                    }
                },
                // Trading cash-flow entries only exist after the repository validates an ex-date.
                has_ex_date: true,
                ex_date_timestamp_micros: flow.ex_date_timestamp_micros,
                available_timestamp_micros: flow.available_timestamp_micros,
                candle_timestamp_micros: candle.timestamp_micros,
                status: match flow.status {
                    crate::repo::market_data_snapshot::CashFlowStatus::Confirmed
                    | crate::repo::market_data_snapshot::CashFlowStatus::Paid => {
                        crate::domain::cash_flow_status::CashFlowStatus::Confirmed
                    }
                    crate::repo::market_data_snapshot::CashFlowStatus::Unknown => {
                        crate::domain::cash_flow_status::CashFlowStatus::Other
                    }
                },
                already_processed: false,
                has_open_position: open_quantity > 0,
                side: if position.is_none_or(|open| open.signal == 1) {
                    crate::domain::position_side::PositionSide::Long
                } else {
                    crate::domain::position_side::PositionSide::Short
                },
                amount_per_unit: fixed_to_f64(flow.amount_per_unit.0),
                quantity: fixed_to_f64(open_quantity),
            },
        )
        .map_err(|_| RuntimeError::InvalidMarketData("Cash-flow values are invalid."))?;
        if !eligibility.is_eligible {
            continue;
        }
        let Some(processed_flag) = processed.get_mut(index) else {
            return Err(RuntimeError::InvalidMarketData(
                "Cash-flow state is invalid.",
            ));
        };
        *processed_flag = true;
        if open_quantity == 0 {
            continue;
        }
        let amount = eligibility.amount;
        *capital = capital
            .checked_add(amount)
            .map_err(|_| RuntimeError::NumericOverflow("cash-flow capital"))?;
        *total = total
            .checked_add(amount)
            .map_err(|_| RuntimeError::NumericOverflow("cash-flow total"))?;
        let Some(open) = position else {
            continue;
        };
        let ex_date = chrono::DateTime::from_timestamp_micros(flow.ex_date_timestamp_micros)
            .map(|timestamp| timestamp.format("%Y-%m-%d %H:%M:%S").to_string())
            .ok_or(RuntimeError::InvalidMarketData(
                "Cash-flow ex-date is invalid.",
            ))?;
        output.push(serde_json::json!({
            "event_id": flow.id,
            "event_type": "dividend_adjustment",
            "ex_date": ex_date,
            "recognized_at": candle.timestamp,
            "order_id": open.order_index + 1,
            "quantity": fixed_to_f64(open.remaining_position_size),
            "amount_per_unit": fixed_to_f64(flow.amount_per_unit.0),
            "amount": fixed_to_f64(eligibility.amount.raw()),
        }));
    }
    Ok(())
}

fn add_cost_totals(order: &mut OrderRecord, costs: &[Money; 7]) -> Result<(), RuntimeError> {
    let mut totals = [Money::ZERO; 7];
    let names = [
        "commission",
        "exchange_fee",
        "clearing_fee",
        "regulatory_fee",
        "transaction_tax",
        "borrow_fee",
        "financing_fee",
    ];
    let existing = names.map(|name| {
        order
            .trade_costs
            .get(name)
            .and_then(serde_json::Value::as_f64)
            .unwrap_or(0.0)
    });
    for ((slot, prior), cost) in totals.iter_mut().zip(existing).zip(costs.iter()) {
        *slot = Money::from_f64(prior)
            .and_then(|money| money.checked_add(*cost))
            .map_err(|_| RuntimeError::NumericOverflow("trade-cost totals"))?;
    }
    order.trade_costs = trade_costs_json(&totals, true);
    Ok(())
}

fn build_intrabar_points(candle: &Candle) -> Result<[IntrabarPoint; EVENT_COUNT], RuntimeError> {
    // Resolve generic OHLC from quote pairs when the database has no midpoint fields.
    let open = resolve_generic_price(candle.open, candle.bid_open, candle.ask_open)?;
    let close = resolve_generic_price(candle.close, candle.bid_close, candle.ask_close)?;
    let raw_low = resolve_generic_optional(candle.low, candle.bid_low, candle.ask_low)?;
    let raw_high = resolve_generic_optional(candle.high, candle.bid_high, candle.ask_high)?;
    let low = raw_low.unwrap_or(open.min(close)).min(open).min(close);
    let high = raw_high.unwrap_or(open.max(close)).max(open).max(close);
    if high < low {
        return Err(RuntimeError::InvalidMarketData("Candle range is inverted."));
    }

    // The price path follows the candle direction, matching the engine's event order.
    let phases = if close < open {
        [
            PHASE_OPEN,
            PHASE_HIGH,
            PHASE_MID_HIGH,
            PHASE_MIDPOINT,
            PHASE_MID_LOW,
            PHASE_LOW,
            PHASE_CLOSE,
        ]
    } else {
        [
            PHASE_OPEN,
            PHASE_LOW,
            PHASE_MID_LOW,
            PHASE_MIDPOINT,
            PHASE_MID_HIGH,
            PHASE_HIGH,
            PHASE_CLOSE,
        ]
    };
    let midpoint = average_fixed(low, high)?;
    let mid_low = average_fixed(low, midpoint)?;
    let mid_high = average_fixed(midpoint, high)?;
    let spread = average_spread(candle)?;
    let (bid_mid_low, ask_mid_low) =
        complete_quote_for_phase(candle, PHASE_MID_LOW, mid_low, low, high, spread)?;
    let (bid_midpoint, ask_midpoint) =
        complete_quote_for_phase(candle, PHASE_MIDPOINT, midpoint, low, high, spread)?;
    let (bid_mid_high, ask_mid_high) =
        complete_quote_for_phase(candle, PHASE_MID_HIGH, mid_high, low, high, spread)?;
    let volume_per_event = candle.volume.map(|volume| volume.0 / 7);
    let mut points = [IntrabarPoint {
        phase: PHASE_OPEN,
        mid: open,
        open,
        high,
        low,
        close,
        mid_low,
        midpoint,
        mid_high,
        bid: None,
        ask: None,
        bid_mid_low,
        bid_midpoint,
        bid_mid_high,
        ask_mid_low,
        ask_midpoint,
        ask_mid_high,
        source_high: high,
        source_low: low,
        volume: volume_per_event,
        volume_type: candle.volume_type,
    }; EVENT_COUNT];

    // Build executable quotes and distribute volume over the seven events.
    for (index, phase) in phases.into_iter().enumerate() {
        let reference = match phase {
            PHASE_OPEN => open,
            PHASE_LOW => low,
            PHASE_MID_LOW => mid_low,
            PHASE_MIDPOINT => midpoint,
            PHASE_MID_HIGH => mid_high,
            PHASE_HIGH => high,
            _ => close,
        };
        let (bid, ask) = complete_quote_for_phase(candle, phase, reference, low, high, spread)?;
        let mid = match (bid, ask) {
            (Some(bid), Some(ask)) => average_fixed(bid, ask)?,
            _ => reference,
        };
        let slot = points
            .get_mut(index)
            .ok_or(RuntimeError::NumericOverflow("intrabar point index"))?;
        *slot = IntrabarPoint {
            phase,
            mid,
            open,
            high,
            low,
            close,
            mid_low,
            midpoint,
            mid_high,
            bid,
            ask,
            bid_mid_low,
            bid_midpoint,
            bid_mid_high,
            ask_mid_low,
            ask_midpoint,
            ask_mid_high,
            source_high: high,
            source_low: low,
            volume: volume_per_event,
            volume_type: candle.volume_type,
        };
    }
    Ok(points)
}

fn resolve_generic_price(
    generic: Option<SnapshotPrice>,
    bid: Option<SnapshotPrice>,
    ask: Option<SnapshotPrice>,
) -> Result<i64, RuntimeError> {
    // Use midpoint when both executable sides are present, otherwise the available quote.
    match (generic, bid, ask) {
        (Some(value), _, _) => Ok(value.0),
        (_, Some(bid), Some(ask)) => average_fixed(bid.0, ask.0),
        (_, Some(value), None) | (_, None, Some(value)) => Ok(value.0),
        (None, None, None) => Err(RuntimeError::InvalidMarketData(
            "Candle is missing an open or close price.",
        )),
    }
}

fn resolve_generic_optional(
    generic: Option<SnapshotPrice>,
    bid: Option<SnapshotPrice>,
    ask: Option<SnapshotPrice>,
) -> Result<Option<i64>, RuntimeError> {
    // Reconstruct a missing candle extreme from its quote pair when possible.
    match (generic, bid, ask) {
        (Some(value), _, _) => Ok(Some(value.0)),
        (_, Some(bid), Some(ask)) => Ok(Some(average_fixed(bid.0, ask.0)?)),
        (_, Some(value), None) | (_, None, Some(value)) => Ok(Some(value.0)),
        (None, None, None) => Ok(None),
    }
}

fn quote_for_phase(
    quotes: [Option<SnapshotPrice>; 4],
    phase: i32,
    low: i64,
    high: i64,
) -> Result<Option<i64>, RuntimeError> {
    // Prefer recorded quotes at primary phases and interpolate intermediate phases.
    let primary_index = match phase {
        PHASE_OPEN => Some(0),
        PHASE_LOW => Some(2),
        PHASE_HIGH => Some(1),
        PHASE_CLOSE => Some(3),
        _ => None,
    };
    if let Some(index) = primary_index {
        return Ok(quotes.get(index).copied().flatten().map(|value| value.0));
    }
    let quote_low = quotes.get(2).copied().flatten().map(|value| value.0);
    let quote_high = quotes.get(1).copied().flatten().map(|value| value.0);
    let (Some(quote_low), Some(quote_high)) = (quote_low, quote_high) else {
        return Ok(None);
    };
    let quote_mid = average_fixed(quote_low, quote_high)?;
    let (left, right) = match phase {
        PHASE_MID_LOW => (quote_low, quote_mid),
        PHASE_MIDPOINT => (quote_mid, quote_mid),
        PHASE_MID_HIGH => (quote_mid, quote_high),
        _ => (low, high),
    };
    Ok(Some(average_fixed(left, right)?))
}

fn average_spread(candle: &Candle) -> Result<Option<i64>, RuntimeError> {
    // Average only recorded non-crossed bid/ask spreads.
    let quotes = [
        (candle.bid_open, candle.ask_open),
        (candle.bid_high, candle.ask_high),
        (candle.bid_low, candle.ask_low),
        (candle.bid_close, candle.ask_close),
    ];
    let mut total = 0_i64;
    let mut count = 0_i64;
    for (bid, ask) in quotes {
        if let (Some(bid), Some(ask)) = (bid, ask) {
            if ask.0 >= bid.0 {
                let spread = ask
                    .0
                    .checked_sub(bid.0)
                    .ok_or(RuntimeError::NumericOverflow("quote spread"))?;
                total = total
                    .checked_add(spread)
                    .ok_or(RuntimeError::NumericOverflow("average quote spread"))?;
                count += 1;
            }
        }
    }
    Ok(if count > 0 { Some(total / count) } else { None })
}

fn complete_quote_for_phase(
    candle: &Candle,
    phase: i32,
    reference: i64,
    low: i64,
    high: i64,
    spread: Option<i64>,
) -> Result<(Option<i64>, Option<i64>), RuntimeError> {
    let bid = quote_for_phase(
        [
            candle.bid_open,
            candle.bid_high,
            candle.bid_low,
            candle.bid_close,
        ],
        phase,
        low,
        high,
    )?;
    let ask = quote_for_phase(
        [
            candle.ask_open,
            candle.ask_high,
            candle.ask_low,
            candle.ask_close,
        ],
        phase,
        low,
        high,
    )?;
    // Fill a missing side from the candle's observed spread where available.
    Ok(match (bid, ask, spread) {
        (None, None, Some(spread)) if spread > 0 => {
            let half = spread / 2;
            (
                Some(
                    reference
                        .checked_sub(half)
                        .ok_or(RuntimeError::NumericOverflow("bid quote"))?,
                ),
                Some(
                    reference
                        .checked_add(half)
                        .ok_or(RuntimeError::NumericOverflow("ask quote"))?,
                ),
            )
        }
        (None, Some(ask), Some(spread)) if spread > 0 => (
            Some(
                ask.checked_sub(spread)
                    .ok_or(RuntimeError::NumericOverflow("bid quote"))?,
            ),
            Some(ask),
        ),
        (Some(bid), None, Some(spread)) if spread > 0 => (
            Some(bid),
            Some(
                bid.checked_add(spread)
                    .ok_or(RuntimeError::NumericOverflow("ask quote"))?,
            ),
        ),
        (bid, ask, _) => (bid, ask),
    })
}

fn average_fixed(left: i64, right: i64) -> Result<i64, RuntimeError> {
    let average = (i128::from(left) + i128::from(right)) / 2;
    i64::try_from(average).map_err(|_| RuntimeError::NumericOverflow("price average"))
}

fn event_is_active(candle: &Candle, config: &BacktestRuntimeConfig) -> Result<bool, RuntimeError> {
    // Restrict execution to the configured date range before checking schedule rules.
    if candle.timestamp_micros < config.from_timestamp_micros
        || candle.timestamp_micros > config.to_timestamp_micros
    {
        return Ok(false);
    }
    let date = parse_timestamp(&candle.timestamp)?;
    let minute = i32::try_from(date.hour() * 60 + date.minute())
        .map_err(|_| RuntimeError::InvalidMarketData("Candle time is invalid."))?;
    let weekday_bit = 1_u8 << date.weekday().num_days_from_monday();
    if config.excluded_weekdays_mask & weekday_bit != 0 {
        return Ok(false);
    }
    // Active windows may wrap across midnight.
    Ok(if config.active_from_minute <= config.active_until_minute {
        (config.active_from_minute..=config.active_until_minute).contains(&minute)
    } else {
        minute >= config.active_from_minute || minute <= config.active_until_minute
    })
}

fn parse_timestamp(value: &str) -> Result<NaiveDateTime, RuntimeError> {
    NaiveDateTime::parse_from_str(value, "%Y-%m-%d %H:%M:%S%.f")
        .or_else(|_| NaiveDateTime::parse_from_str(value, "%Y-%m-%d %H:%M:%S"))
        .map_err(|_| RuntimeError::InvalidMarketData("Candle timestamp is invalid."))
}

fn previous_candle_prices(
    snapshot: &MarketDataSnapshot,
    candle_index: usize,
) -> (Option<i64>, Option<i64>, Option<i64>, Option<i64>) {
    // Strategy context references only the immediately preceding candle.
    let Some(previous) = candle_index
        .checked_sub(1)
        .and_then(|index| snapshot.candles.get(index))
    else {
        return (None, None, None, None);
    };
    (
        previous.low.map(|price| price.0),
        previous.high.map(|price| price.0),
        previous.bid_low.map(|price| price.0),
        previous.ask_high.map(|price| price.0),
    )
}

fn make_decision_record(
    snapshot: &MarketDataSnapshot,
    timeframe_type_id: u64,
    candle: &Candle,
    point: IntrabarPoint,
    decision: StrategyDecision,
    entry_status: &'static str,
) -> DecisionRecord {
    let (open, high, low, close, bid, ask) = (
        fixed_to_f64(point.open),
        fixed_to_f64(point.high),
        fixed_to_f64(point.low),
        fixed_to_f64(point.close),
        point.bid.map(fixed_to_f64),
        point.ask.map(fixed_to_f64),
    );
    let (bid_open, bid_high, bid_low, bid_close) = quote_fields(candle, true);
    let (ask_open, ask_high, ask_low, ask_close) = quote_fields(candle, false);
    let phase_name = phase_name(point.phase);
    DecisionRecord {
        candle: DecisionCandle {
            id: candle.id,
            pair_id: snapshot.market_pair_id,
            timeframe_type_id,
            price_date: candle.timestamp.clone(),
            open,
            high,
            low,
            close,
            mid_low: fixed_to_f64(point.mid_low),
            midpoint: fixed_to_f64(point.midpoint),
            mid_high: fixed_to_f64(point.mid_high),
            source_high: fixed_to_f64(point.source_high),
            source_low: fixed_to_f64(point.source_low),
            bid_open: bid_open.or(bid),
            bid_high: bid_high.or(bid),
            bid_low: bid_low.or(bid),
            bid_close: bid_close.or(bid),
            bid_mid_low: point.bid_mid_low.map(fixed_to_f64),
            bid_midpoint: point.bid_midpoint.map(fixed_to_f64),
            bid_mid_high: point.bid_mid_high.map(fixed_to_f64),
            ask_open: ask_open.or(ask),
            ask_high: ask_high.or(ask),
            ask_low: ask_low.or(ask),
            ask_close: ask_close.or(ask),
            ask_mid_low: point.ask_mid_low.map(fixed_to_f64),
            ask_midpoint: point.ask_midpoint.map(fixed_to_f64),
            ask_mid_high: point.ask_mid_high.map(fixed_to_f64),
            volume: point.volume.map(fixed_to_f64),
            volume_type: volume_type_name(candle.volume_type).to_string(),
            intrabar_phase: phase_name.to_string(),
        },
        result: false,
        signal: signal_name(decision.signal).to_string(),
        quantity: decision.quantity.map(fixed_to_f64),
        quantity_unit: snapshot.quantity_unit.clone(),
        stop_loss: decision.stop_loss.map(fixed_to_f64),
        take_profit: decision.take_profit.map(fixed_to_f64),
        entry_order_status: entry_status.to_string(),
        entry_limit_price: None,
        entry_rejection_reason: None,
    }
}

fn quote_fields(
    candle: &Candle,
    bid: bool,
) -> (Option<f64>, Option<f64>, Option<f64>, Option<f64>) {
    let quotes = if bid {
        [
            candle.bid_open,
            candle.bid_high,
            candle.bid_low,
            candle.bid_close,
        ]
    } else {
        [
            candle.ask_open,
            candle.ask_high,
            candle.ask_low,
            candle.ask_close,
        ]
    };
    (
        quotes[0].map(|value| fixed_to_f64(value.0)),
        quotes[1].map(|value| fixed_to_f64(value.0)),
        quotes[2].map(|value| fixed_to_f64(value.0)),
        quotes[3].map(|value| fixed_to_f64(value.0)),
    )
}

#[allow(clippy::too_many_arguments)]
fn create_entry(
    snapshot: &MarketDataSnapshot,
    config: &BacktestRuntimeConfig,
    candle: &Candle,
    point: IntrabarPoint,
    decision: StrategyDecision,
    capital: &mut Money,
    orders: &mut Vec<OrderRecord>,
    total_trade_costs: &mut Money,
    random_state: &mut u32,
) -> Result<EntryCreationOutcome, RuntimeError> {
    let reference_price = if decision.signal == 1 {
        point.ask.unwrap_or(point.mid)
    } else {
        point.bid.unwrap_or(point.mid)
    };
    let Some(strategy_quantity) = normalize_strategy_quantity(
        decision.quantity.unwrap_or(config.minimum_quantity.raw()),
        config,
    )?
    else {
        return Ok(EntryCreationOutcome::Rejected("below_minimum_quantity"));
    };
    let requested = multiply_ratio(strategy_quantity, config.quantity_multiplier)?;
    let pnl_multiplier = divide_ratio(config.pnl_per_price_unit, config.quantity_multiplier)?;
    let requested_risk_amount = match decision.stop_loss {
        Some(stop) => fixed_product(
            reference_price
                .checked_sub(stop)
                .ok_or(RuntimeError::NumericOverflow("stop-loss distance"))?
                .checked_abs()
                .ok_or(RuntimeError::NumericOverflow("stop-loss distance"))?,
            requested,
            pnl_multiplier,
        )?
        .checked_abs()
        .ok_or(RuntimeError::NumericOverflow("risk amount"))?,
        None => 0,
    };
    let order_id = orders
        .len()
        .checked_add(1)
        .and_then(|index| u64::try_from(index).ok())
        .ok_or(RuntimeError::NumericOverflow("order id"))?;
    let mut capacity = event_capacity(point, config)?;
    let initial_fill = calculate_fill_quantity(requested, requested, config, &mut capacity)?;
    if initial_fill > 0 && initial_fill < minimum_position_quantity(config)? {
        return Ok(EntryCreationOutcome::Rejected("partial_fill_below_minimum"));
    }
    let margin_price = if initial_fill > 0 {
        apply_slippage(
            point,
            reference_price,
            initial_fill,
            true,
            decision.signal == 1,
            config.slippage,
            random_state,
        )?
    } else {
        reference_price
    };
    let notional = multiply(Price::from_raw(margin_price), Quantity::from_raw(requested))
        .map_err(|_| RuntimeError::NumericOverflow("entry notional"))?;
    let required_margin = multiply_ratio(notional.raw(), config.initial_margin_rate)?;
    if required_margin > capital.raw() {
        return Err(RuntimeError::InsufficientMargin);
    }
    let order = OrderRecord {
        id: order_id,
        entry_decision_index: 0,
        signal: signal_name(decision.signal).to_string(),
        open_date: candle.timestamp.clone(),
        close_date: None,
        entry_price: fixed_to_f64(margin_price),
        entry_price_source: entry_price_source(point.phase, decision.signal == 1).to_string(),
        stop_loss: decision.stop_loss.map(fixed_to_f64),
        take_profit: decision.take_profit.map(fixed_to_f64),
        close_reason: None,
        close_price: None,
        strategy_quantity: fixed_to_f64(strategy_quantity),
        quantity_unit: snapshot.quantity_unit.clone(),
        quantity_multiplier: fixed_to_f64(config.quantity_multiplier),
        pnl_multiplier: fixed_to_f64(pnl_multiplier),
        closest_to_stop_loss: None,
        closest_to_take_profit: None,
        adverse_extreme: None,
        favorable_extreme: None,
        entry_spread: None,
        minimum_spread: None,
        maximum_spread: None,
        has_observed_spread: None,
        risk_amount: 0.0,
        requested_risk_amount: fixed_to_f64(requested_risk_amount),
        position_size: 0.0,
        requested_position_size: fixed_to_f64(requested),
        remaining_entry_quantity: fixed_to_f64(requested),
        remaining_position_size: 0.0,
        closed_position_size: 0.0,
        cancelled_entry_quantity: 0.0,
        cancelled_exit_quantity: 0.0,
        entry_fills: Vec::new(),
        exit_fills: Vec::new(),
        trade_costs: trade_costs_json(&[Money::ZERO; 7], true),
        realized_profit_loss: 0.0,
        capital_at_open: fixed_to_f64(capital.raw()),
        profit_loss: 0.0,
        capital_after_close: None,
        portfolio_allocation_factor: None,
        portfolio_requested_risk_amount: None,
        portfolio_allocated_risk_amount: None,
        portfolio_entry_rejected: None,
        portfolio_rejection_reason: None,
    };
    let order_index = orders.len();
    orders.push(order);
    let mut position = OpenPosition {
        order_index,
        signal: decision.signal,
        entry_price: reference_price,
        stop_loss: decision.stop_loss,
        take_profit: decision.take_profit,
        position_size: 0,
        requested_position_size: requested,
        remaining_entry_quantity: requested,
        remaining_position_size: 0,
        closed_position_size: 0,
        pnl_multiplier,
        pending_exit: None,
        entry_decision_index: 0,
        charged_entry_costs: [false; 5],
        charged_exit_costs: [false; 5],
        entry_lots: Vec::new(),
        observations: OrderObservations::default(),
    };
    if initial_fill > 0 {
        add_entry_fill(
            &mut position,
            orders,
            config,
            candle,
            point,
            initial_fill,
            reference_price,
            Some(margin_price),
            capital,
            total_trade_costs,
            random_state,
        )?;
    }
    Ok(EntryCreationOutcome::Open(Box::new(position)))
}

#[allow(clippy::too_many_arguments)]
fn add_entry_fill(
    position: &mut OpenPosition,
    orders: &mut [OrderRecord],
    config: &BacktestRuntimeConfig,
    candle: &Candle,
    point: IntrabarPoint,
    quantity: i64,
    reference_price: i64,
    price_already_slipped: Option<i64>,
    capital: &mut Money,
    total_trade_costs: &mut Money,
    random_state: &mut u32,
) -> Result<(), RuntimeError> {
    let execution_price = match price_already_slipped {
        Some(price) => price,
        None => apply_slippage(
            point,
            reference_price,
            quantity,
            true,
            position.signal == 1,
            config.slippage,
            random_state,
        )?,
    };
    record_entry_spread_fill(position, point, quantity)?;
    let remaining_before = position.remaining_entry_quantity;
    let new_position_size = position
        .position_size
        .checked_add(quantity)
        .ok_or(RuntimeError::NumericOverflow("position size"))?;
    let weighted_notional = i128::from(position.entry_price)
        .checked_mul(i128::from(position.position_size))
        .and_then(|value| {
            i128::from(execution_price)
                .checked_mul(i128::from(quantity))
                .and_then(|fill| value.checked_add(fill))
        })
        .ok_or(RuntimeError::NumericOverflow("average entry price"))?;
    let average_price = i64::try_from(weighted_notional / i128::from(new_position_size))
        .map_err(|_| RuntimeError::NumericOverflow("average entry price"))?;
    position.entry_price = average_price;
    position.position_size = new_position_size;
    position.remaining_entry_quantity = position
        .remaining_entry_quantity
        .checked_sub(quantity)
        .ok_or(RuntimeError::NumericOverflow("remaining entry quantity"))?;
    position.remaining_position_size = position
        .remaining_position_size
        .checked_add(quantity)
        .ok_or(RuntimeError::NumericOverflow("remaining position size"))?;
    position.entry_lots.push(EntryLot {
        quantity,
        price: execution_price,
        timestamp_micros: candle.timestamp_micros,
    });
    let costs = calculate_transaction_costs(
        config,
        quantity,
        execution_price,
        1,
        &mut position.charged_entry_costs,
    )?;
    let cost_total = sum_costs(&costs)?;
    *capital = capital
        .checked_add(Money::from_raw(
            cost_total
                .raw()
                .checked_neg()
                .ok_or(RuntimeError::NumericOverflow("entry costs"))?,
        ))
        .map_err(|_| RuntimeError::NumericOverflow("capital"))?;
    *total_trade_costs = total_trade_costs
        .checked_add(cost_total)
        .map_err(|_| RuntimeError::NumericOverflow("total trade costs"))?;
    let order = orders
        .get_mut(position.order_index)
        .ok_or(RuntimeError::InvalidMarketData(
            "Open order index is invalid.",
        ))?;
    add_cost_totals(order, &costs)?;
    order.entry_price = fixed_to_f64(average_price);
    order.position_size = fixed_to_f64(position.position_size);
    order.remaining_entry_quantity = fixed_to_f64(position.remaining_entry_quantity);
    order.remaining_position_size = fixed_to_f64(position.remaining_position_size);
    let risk_amount = position
        .stop_loss
        .map(|stop| {
            fixed_product(
                average_price
                    .checked_sub(stop)
                    .ok_or(RuntimeError::NumericOverflow("stop-loss distance"))?
                    .checked_abs()
                    .ok_or(RuntimeError::NumericOverflow("stop-loss distance"))?,
                position.position_size,
                position.pnl_multiplier,
            )
        })
        .transpose()?
        .unwrap_or(0);
    order.risk_amount = fixed_to_f64(risk_amount);
    order.realized_profit_loss = Money::from_f64(order.realized_profit_loss)
        .and_then(|current| {
            current.checked_add(Money::from_raw(
                cost_total
                    .raw()
                    .checked_neg()
                    .ok_or(numerical::fixed_point::FixedPointError::Overflow)?,
            ))
        })
        .map(|value| fixed_to_f64(value.raw()))
        .map_err(|_| RuntimeError::NumericOverflow("order entry costs"))?;
    order.entry_fills.push(FillRecord {
        quantity: fixed_to_f64(quantity),
        price: fixed_to_f64(execution_price),
        date: candle.timestamp.clone(),
        source: entry_price_source(point.phase, position.signal == 1).to_string(),
        requested_quantity: fixed_to_f64(remaining_before),
        remaining_quantity: fixed_to_f64(position.remaining_entry_quantity),
        fill_ratio: if remaining_before > 0 {
            fixed_to_f64(quantity) / fixed_to_f64(remaining_before)
        } else {
            0.0
        },
        status: if position.remaining_entry_quantity == 0 {
            "filled".to_string()
        } else {
            "partial".to_string()
        },
        trade_costs: trade_costs_json(&costs, false),
        gross_profit_loss: None,
        profit_loss: None,
        capital_after: None,
        reason: None,
    });
    Ok(())
}

fn calculate_holding_costs(
    position: &mut OpenPosition,
    config: &BacktestRuntimeConfig,
    quantity: i64,
    exit_timestamp_micros: i64,
) -> Result<[Money; 7], RuntimeError> {
    let mut costs = [Money::ZERO; 7];
    if !config.trade_costs_enabled {
        return Ok(costs);
    }
    let mut remaining = quantity;
    let mut notional_days = 0_i64;
    for lot in &mut position.entry_lots {
        if remaining <= 0 {
            break;
        }
        let consumed = remaining.min(lot.quantity);
        if consumed <= 0 {
            continue;
        }
        let duration = exit_timestamp_micros
            .checked_sub(lot.timestamp_micros)
            .ok_or(RuntimeError::NumericOverflow("holding duration"))?;
        if duration < 0 {
            return Err(RuntimeError::InvalidMarketData("Exit precedes entry."));
        }
        let notional = fixed_product(lot.price, consumed, SCALE)?;
        let contribution =
            i64::try_from((i128::from(notional) * i128::from(duration)) / 86_400_000_000_i128)
                .map_err(|_| RuntimeError::NumericOverflow("holding notional-days"))?;
        notional_days = notional_days
            .checked_add(contribution)
            .ok_or(RuntimeError::NumericOverflow("holding notional-days"))?;
        lot.quantity = lot
            .quantity
            .checked_sub(consumed)
            .ok_or(RuntimeError::NumericOverflow("entry lot quantity"))?;
        remaining -= consumed;
    }
    if remaining != 0 {
        return Err(RuntimeError::InvalidMarketData(
            "Exit quantity exceeds recorded entry fills.",
        ));
    }
    for (offset, setting) in config.trade_costs.iter().skip(5).enumerate() {
        if !setting.enabled
            || setting.method != 3
            || (setting.applies_to != 0 && setting.applies_to != 2)
        {
            continue;
        }
        let rate = Money::from_f64(setting.rate)
            .map_err(|_| RuntimeError::InvalidConfiguration("Holding-cost rate is invalid."))?
            .raw();
        let value = multiply_ratio(notional_days, rate)? / 100;
        let index = 5 + offset;
        let Some(cost) = costs.get_mut(index) else {
            return Err(RuntimeError::InvalidConfiguration(
                "Holding-cost index is invalid.",
            ));
        };
        *cost = Money::from_raw(value);
    }
    Ok(costs)
}

#[allow(clippy::too_many_arguments)]
fn add_exit_fill(
    position: &mut OpenPosition,
    orders: &mut [OrderRecord],
    config: &BacktestRuntimeConfig,
    candle: &Candle,
    point: IntrabarPoint,
    quantity: i64,
    requested_quantity: i64,
    reference_price: i64,
    reason: &'static str,
    capital: &mut Money,
    total_trade_costs: &mut Money,
    gross_realized_profit_loss: &mut Money,
    random_state: &mut u32,
) -> Result<(), RuntimeError> {
    let remaining_before = position.remaining_position_size;
    let execution_price = apply_slippage(
        point,
        reference_price,
        quantity,
        false,
        position.signal != 1,
        config.slippage,
        random_state,
    )?;
    let mut costs = calculate_transaction_costs(
        config,
        quantity,
        execution_price,
        2,
        &mut position.charged_exit_costs,
    )?;
    let holding_costs =
        calculate_holding_costs(position, config, quantity, candle.timestamp_micros)?;
    for (cost, holding) in costs.iter_mut().zip(holding_costs) {
        *cost = cost
            .checked_add(holding)
            .map_err(|_| RuntimeError::NumericOverflow("trade costs"))?;
    }
    let cost_total = sum_costs(&costs)?;
    let gross = calculate_profit_loss(
        position.entry_price,
        execution_price,
        quantity,
        position.pnl_multiplier,
        position.signal == 1,
    )?;
    let net = gross
        .checked_add(Money::from_raw(
            cost_total
                .raw()
                .checked_neg()
                .ok_or(RuntimeError::NumericOverflow("exit costs"))?,
        ))
        .map_err(|_| RuntimeError::NumericOverflow("net profit/loss"))?;
    *capital = capital
        .checked_add(net)
        .map_err(|_| RuntimeError::NumericOverflow("capital"))?;
    *gross_realized_profit_loss = gross_realized_profit_loss
        .checked_add(gross)
        .map_err(|_| RuntimeError::NumericOverflow("gross realized profit/loss"))?;
    *total_trade_costs = total_trade_costs
        .checked_add(cost_total)
        .map_err(|_| RuntimeError::NumericOverflow("total trade costs"))?;
    position.remaining_position_size = position
        .remaining_position_size
        .checked_sub(quantity)
        .ok_or(RuntimeError::NumericOverflow("remaining position size"))?;
    position.closed_position_size = position
        .closed_position_size
        .checked_add(quantity)
        .ok_or(RuntimeError::NumericOverflow("closed position size"))?;
    let order = orders
        .get_mut(position.order_index)
        .ok_or(RuntimeError::InvalidMarketData(
            "Open order index is invalid.",
        ))?;
    add_cost_totals(order, &costs)?;
    order.remaining_position_size = fixed_to_f64(position.remaining_position_size);
    order.closed_position_size = fixed_to_f64(position.closed_position_size);
    order.realized_profit_loss = Money::from_f64(order.realized_profit_loss)
        .and_then(|current| current.checked_add(net))
        .map(|value| fixed_to_f64(value.raw()))
        .map_err(|_| RuntimeError::NumericOverflow("order realized profit/loss"))?;
    order.exit_fills.push(FillRecord {
        quantity: fixed_to_f64(quantity),
        price: fixed_to_f64(execution_price),
        date: candle.timestamp.clone(),
        source: exit_source(position.signal).to_string(),
        requested_quantity: fixed_to_f64(requested_quantity),
        remaining_quantity: fixed_to_f64(position.remaining_position_size),
        fill_ratio: if remaining_before > 0 {
            fixed_to_f64(quantity) / fixed_to_f64(remaining_before)
        } else {
            0.0
        },
        status: if position.remaining_position_size == 0 {
            "filled".to_string()
        } else {
            "partial".to_string()
        },
        trade_costs: trade_costs_json(&costs, false),
        gross_profit_loss: Some(fixed_to_f64(gross.raw())),
        profit_loss: Some(fixed_to_f64(net.raw())),
        capital_after: Some(fixed_to_f64(capital.raw())),
        reason: Some(reason.to_string()),
    });
    if position.remaining_position_size == 0 {
        order.close_date = Some(candle.timestamp.clone());
        order.close_reason = Some(reason.to_string());
        order.close_price = Some(fixed_to_f64(execution_price));
        order.profit_loss = order.realized_profit_loss;
        order.capital_after_close = Some(fixed_to_f64(capital.raw()));
    }
    Ok(())
}

fn determine_exit(
    position: &OpenPosition,
    point: IntrabarPoint,
    strategy_signal: i32,
) -> Option<(&'static str, i64)> {
    // Stop loss has priority over take profit when both thresholds cross on one point.
    let executable = if position.signal == 1 {
        point.bid.unwrap_or(point.mid)
    } else {
        point.ask.unwrap_or(point.mid)
    };
    let stop_hit = position.stop_loss.is_some_and(|stop| {
        if position.signal == 1 {
            executable <= stop
        } else {
            executable >= stop
        }
    });
    if stop_hit {
        return position.stop_loss.map(|price| ("stop_loss", price));
    }
    let target_hit = position.take_profit.is_some_and(|target| {
        if position.signal == 1 {
            executable >= target
        } else {
            executable <= target
        }
    });
    if target_hit {
        return position.take_profit.map(|price| ("take_profit", price));
    }
    if strategy_signal == 3
        || (strategy_signal == 1 && position.signal == 2)
        || (strategy_signal == 2 && position.signal == 1)
    {
        return Some(("strategy_close", executable));
    }
    None
}

fn observe_position_price(
    position: &mut OpenPosition,
    candle: &Candle,
    point: IntrabarPoint,
) -> Result<(), RuntimeError> {
    record_spread_observation(position, point)?;
    let is_long = position.signal == 1;
    let price = if is_long {
        point.bid.unwrap_or(point.mid)
    } else {
        point.ask.unwrap_or(point.mid)
    };
    let source = observation_source(point, is_long);
    let new_observation = || PriceObservation {
        price,
        timestamp: candle.timestamp.clone(),
        source,
    };

    let replace_adverse = position
        .observations
        .adverse_extreme
        .as_ref()
        .is_none_or(|current| {
            if is_long {
                price < current.price
            } else {
                price > current.price
            }
        });
    if replace_adverse {
        position.observations.adverse_extreme = Some(new_observation());
    }

    let replace_favorable =
        position
            .observations
            .favorable_extreme
            .as_ref()
            .is_none_or(|current| {
                if is_long {
                    price > current.price
                } else {
                    price < current.price
                }
            });
    if replace_favorable {
        position.observations.favorable_extreme = Some(new_observation());
    }

    if let Some(stop_loss) = position.stop_loss {
        if should_replace_closest(
            position.observations.closest_to_stop_loss.as_ref(),
            price,
            stop_loss,
        )? {
            position.observations.closest_to_stop_loss = Some(new_observation());
        }
    }
    if let Some(take_profit) = position.take_profit {
        if should_replace_closest(
            position.observations.closest_to_take_profit.as_ref(),
            price,
            take_profit,
        )? {
            position.observations.closest_to_take_profit = Some(new_observation());
        }
    }

    Ok(())
}

fn record_spread_observation(
    position: &mut OpenPosition,
    point: IntrabarPoint,
) -> Result<Option<i64>, RuntimeError> {
    let Some(spread) = point
        .bid
        .zip(point.ask)
        .filter(|(bid, ask)| ask >= bid)
        .map(|(bid, ask)| {
            ask.checked_sub(bid)
                .ok_or(RuntimeError::NumericOverflow("observed spread"))
        })
        .transpose()?
    else {
        return Ok(None);
    };

    let observations = &mut position.observations;
    observations.has_observed_spread = true;
    observations.minimum_spread = Some(
        observations
            .minimum_spread
            .map_or(spread, |current| current.min(spread)),
    );
    observations.maximum_spread = Some(
        observations
            .maximum_spread
            .map_or(spread, |current| current.max(spread)),
    );

    Ok(Some(spread))
}

fn record_entry_spread_fill(
    position: &mut OpenPosition,
    point: IntrabarPoint,
    quantity: i64,
) -> Result<(), RuntimeError> {
    let Some(spread) = record_spread_observation(position, point)? else {
        return Ok(());
    };
    position.observations.entry_spread_weighted = position
        .observations
        .entry_spread_weighted
        .checked_add(
            i128::from(spread)
                .checked_mul(i128::from(quantity))
                .ok_or(RuntimeError::NumericOverflow("weighted entry spread"))?,
        )
        .ok_or(RuntimeError::NumericOverflow("weighted entry spread"))?;
    position.observations.entry_spread_quantity = position
        .observations
        .entry_spread_quantity
        .checked_add(quantity)
        .ok_or(RuntimeError::NumericOverflow("entry spread quantity"))?;

    Ok(())
}

fn should_replace_closest(
    current: Option<&PriceObservation>,
    candidate_price: i64,
    level: i64,
) -> Result<bool, RuntimeError> {
    let candidate_distance = absolute_price_difference(candidate_price, level)?;
    match current {
        Some(current) => Ok(candidate_distance < absolute_price_difference(current.price, level)?),
        None => Ok(true),
    }
}

fn persist_position_observations(
    position: &OpenPosition,
    orders: &mut [OrderRecord],
) -> Result<(), RuntimeError> {
    let order = orders
        .get_mut(position.order_index)
        .ok_or(RuntimeError::InvalidMarketData(
            "Open order index is invalid.",
        ))?;
    order.adverse_extreme = serialize_observation(
        position.observations.adverse_extreme.as_ref(),
        position.entry_price,
    )?;
    order.favorable_extreme = serialize_observation(
        position.observations.favorable_extreme.as_ref(),
        position.entry_price,
    )?;
    order.entry_spread = if position.observations.entry_spread_quantity > 0 {
        let average = position.observations.entry_spread_weighted
            / i128::from(position.observations.entry_spread_quantity);
        Some(fixed_to_f64(i64::try_from(average).map_err(|_| {
            RuntimeError::NumericOverflow("average entry spread")
        })?))
    } else {
        None
    };
    order.minimum_spread = position.observations.minimum_spread.map(fixed_to_f64);
    order.maximum_spread = position.observations.maximum_spread.map(fixed_to_f64);
    order.has_observed_spread = Some(position.observations.has_observed_spread);
    order.closest_to_stop_loss = match (
        position.observations.closest_to_stop_loss.as_ref(),
        position.stop_loss,
    ) {
        (Some(observation), Some(stop_loss)) => {
            serialize_observation(Some(observation), stop_loss)?
        }
        _ => None,
    };
    order.closest_to_take_profit = match (
        position.observations.closest_to_take_profit.as_ref(),
        position.take_profit,
    ) {
        (Some(observation), Some(take_profit)) => {
            serialize_observation(Some(observation), take_profit)?
        }
        _ => None,
    };

    Ok(())
}

fn serialize_observation(
    observation: Option<&PriceObservation>,
    distance_from: i64,
) -> Result<Option<serde_json::Value>, RuntimeError> {
    observation
        .map(|observation| {
            let distance = absolute_price_difference(observation.price, distance_from)?;

            Ok(serde_json::json!({
                "price": fixed_to_f64(observation.price),
                "date": observation.timestamp,
                "source": observation.source,
                "distance": fixed_to_f64(distance),
            }))
        })
        .transpose()
}

fn absolute_price_difference(left: i64, right: i64) -> Result<i64, RuntimeError> {
    left.checked_sub(right)
        .and_then(i64::checked_abs)
        .ok_or(RuntimeError::NumericOverflow("order observation distance"))
}

fn observation_source(point: IntrabarPoint, is_long: bool) -> &'static str {
    let has_executable_quote = if is_long {
        point.bid.is_some()
    } else {
        point.ask.is_some()
    };
    if has_executable_quote {
        return entry_price_source(point.phase, !is_long);
    }

    match point.phase {
        PHASE_OPEN => "mid_open",
        PHASE_LOW => "mid_low",
        PHASE_MID_LOW => "mid_mid_low",
        PHASE_MIDPOINT => "mid_midpoint",
        PHASE_MID_HIGH => "mid_mid_high",
        PHASE_HIGH => "mid_high",
        _ => "mid_close",
    }
}

fn calculate_profit_loss(
    entry_price: i64,
    exit_price: i64,
    quantity: i64,
    pnl_multiplier: i64,
    is_long: bool,
) -> Result<Money, RuntimeError> {
    let delta = if is_long {
        exit_price.checked_sub(entry_price)
    } else {
        entry_price.checked_sub(exit_price)
    }
    .ok_or(RuntimeError::NumericOverflow("price difference"))?;
    Ok(Money::from_raw(fixed_product(
        delta,
        quantity,
        pnl_multiplier,
    )?))
}

fn fixed_product(left: i64, middle: i64, right: i64) -> Result<i64, RuntimeError> {
    let product = i128::from(left)
        .checked_mul(i128::from(middle))
        .and_then(|value| value.checked_mul(i128::from(right)))
        .ok_or(RuntimeError::NumericOverflow("fixed-point product"))?;
    let scaled = product / i128::from(SCALE) / i128::from(SCALE);
    i64::try_from(scaled).map_err(|_| RuntimeError::NumericOverflow("fixed-point result"))
}

fn multiply_ratio(value: i64, ratio: i64) -> Result<i64, RuntimeError> {
    let product = i128::from(value)
        .checked_mul(i128::from(ratio))
        .ok_or(RuntimeError::NumericOverflow("fixed-point ratio"))?;
    let scaled = product / i128::from(SCALE);
    i64::try_from(scaled).map_err(|_| RuntimeError::NumericOverflow("fixed-point ratio"))
}

fn normalize_strategy_quantity(
    strategy_quantity: i64,
    config: &BacktestRuntimeConfig,
) -> Result<Option<i64>, RuntimeError> {
    if strategy_quantity <= 0 {
        return Err(RuntimeError::InvalidMarketData(
            "Strategy quantity must be positive.",
        ));
    }

    let step = config.quantity_step.raw();
    let normalized = strategy_quantity / step * step;
    if normalized < config.minimum_quantity.raw() {
        return Ok(None);
    }

    Ok(Some(normalized))
}

fn minimum_position_quantity(config: &BacktestRuntimeConfig) -> Result<i64, RuntimeError> {
    let minimum = multiply_ratio(config.minimum_quantity.raw(), config.quantity_multiplier)?;
    if minimum <= 0 {
        return Err(RuntimeError::InvalidMarketData(
            "Minimum quantity is below position precision.",
        ));
    }

    Ok(minimum)
}

fn reject_pending_entry(
    position: &mut OpenPosition,
    orders: &mut [OrderRecord],
    decisions: &mut [DecisionRecord],
    reason: &'static str,
) -> Result<(), RuntimeError> {
    let cancelled_quantity = position.remaining_entry_quantity;
    if cancelled_quantity <= 0 {
        return Ok(());
    }

    position.remaining_entry_quantity = 0;
    let order = orders
        .get_mut(position.order_index)
        .ok_or(RuntimeError::InvalidMarketData(
            "Open order index is invalid.",
        ))?;
    order.cancelled_entry_quantity = fixed_to_f64(
        Money::from_f64(order.cancelled_entry_quantity)
            .and_then(|cancelled| cancelled.checked_add(Money::from_raw(cancelled_quantity)))
            .map_err(|_| RuntimeError::NumericOverflow("cancelled entry quantity"))?
            .raw(),
    );
    order.remaining_entry_quantity = 0.0;

    let decision =
        decisions
            .get_mut(position.entry_decision_index)
            .ok_or(RuntimeError::InvalidMarketData(
                "Entry decision index is invalid.",
            ))?;
    decision.entry_order_status = if position.position_size == 0 {
        "rejected".to_string()
    } else {
        "cancelled".to_string()
    };
    decision.entry_rejection_reason = Some(reason.to_string());

    Ok(())
}

fn divide_ratio(numerator: i64, denominator: i64) -> Result<i64, RuntimeError> {
    if denominator <= 0 {
        return Err(RuntimeError::InvalidMarketData(
            "Contract quantity multiplier must be positive.",
        ));
    }

    let scaled_numerator = i128::from(numerator)
        .checked_mul(i128::from(SCALE))
        .ok_or(RuntimeError::NumericOverflow("fixed-point ratio"))?;
    let divisor = i128::from(denominator);
    let mut quotient = scaled_numerator
        .checked_div(divisor)
        .ok_or(RuntimeError::NumericOverflow("fixed-point ratio"))?;
    let remainder = scaled_numerator
        .checked_rem(divisor)
        .ok_or(RuntimeError::NumericOverflow("fixed-point ratio"))?;
    let rounds_away = remainder
        .checked_abs()
        .and_then(|value| value.checked_mul(2))
        .ok_or(RuntimeError::NumericOverflow("fixed-point ratio"))?
        >= divisor;

    if rounds_away {
        let adjustment = if scaled_numerator < 0 { -1 } else { 1 };
        quotient = quotient
            .checked_add(adjustment)
            .ok_or(RuntimeError::NumericOverflow("fixed-point ratio"))?;
    }

    i64::try_from(quotient).map_err(|_| RuntimeError::NumericOverflow("fixed-point ratio"))
}

fn signal_name(signal: i32) -> &'static str {
    match signal {
        1 => "long",
        2 => "short",
        3 => "close",
        _ => "none",
    }
}

fn phase_name(phase: i32) -> &'static str {
    match phase {
        PHASE_OPEN => "open",
        PHASE_LOW => "low",
        PHASE_MID_LOW => "mid_low",
        PHASE_MIDPOINT => "midpoint",
        PHASE_MID_HIGH => "mid_high",
        PHASE_HIGH => "high",
        _ => "close",
    }
}

fn volume_type_name(volume_type: crate::repo::market_data_snapshot::VolumeType) -> &'static str {
    use crate::repo::market_data_snapshot::VolumeType;
    match volume_type {
        VolumeType::None => "unknown",
        VolumeType::Traded => "traded",
        VolumeType::Tick => "tick",
        VolumeType::Other => "other",
    }
}

fn exit_source(signal: i32) -> &'static str {
    if signal == 1 { "bid" } else { "ask" }
}

fn entry_price_source(phase: i32, is_buy: bool) -> &'static str {
    match (phase, is_buy) {
        (PHASE_OPEN, true) => "ask_open",
        (PHASE_OPEN, false) => "bid_open",
        (PHASE_LOW, true) => "ask_low",
        (PHASE_LOW, false) => "bid_low",
        (PHASE_MID_LOW, true) => "ask_mid_low",
        (PHASE_MID_LOW, false) => "bid_mid_low",
        (PHASE_MIDPOINT, true) => "ask_midpoint",
        (PHASE_MIDPOINT, false) => "bid_midpoint",
        (PHASE_MID_HIGH, true) => "ask_mid_high",
        (PHASE_MID_HIGH, false) => "bid_mid_high",
        (PHASE_HIGH, true) => "ask_high",
        (PHASE_HIGH, false) => "bid_high",
        (PHASE_CLOSE, true) => "ask_close",
        _ => "bid_close",
    }
}

#[allow(clippy::cast_precision_loss)]
fn fixed_to_f64(value: i64) -> f64 {
    value as f64 / SCALE as f64
}

#[cfg(test)]
#[allow(clippy::expect_used)]
#[path = "../../tests/unit/process/run_backtest_runtime_compatibility_test.rs"]
mod compatibility_tests;

#[cfg(test)]
#[allow(clippy::expect_used)]
#[path = "../../tests/feature/backtest_runtime_feature_test.rs"]
mod feature_tests;

#[cfg(test)]
#[allow(clippy::expect_used)]
mod tests {
    use super::{
        BacktestRuntimeConfig, EntryCreationOutcome, EntryLot, IntrabarPoint, OpenPosition,
        OrderObservations, PartialFillMode, RuntimeError, SCALE, SlippageConfig, SlippageDirection,
        SlippageDistribution, SlippageMode, TradeCostSetting, apply_slippage,
        build_intrabar_points, calculate_fill_quantity, calculate_holding_costs,
        calculate_profit_loss, calculate_transaction_costs, create_entry, divide_ratio,
        event_capacity, fixed_product, make_decision_record, minimum_position_quantity,
        multiply_ratio, normalize_strategy_quantity, record_entry_spread_fill,
        reject_pending_entry, validate_config,
    };
    use crate::process::strategy::StrategyDecision;
    use crate::repo::market_data_snapshot::{
        Candle, MarketDataSnapshot, Money as SnapshotMoney, Price, Quantity as SnapshotQuantity,
        VolumeType,
    };
    use numerical::fixed_point::{Money, Quantity, SCALE as FIXED_SCALE};

    #[test]
    fn records_entry_weighted_and_active_spread_extremes() {
        let mut position = OpenPosition {
            order_index: 0,
            signal: 1,
            entry_price: 100 * FIXED_SCALE,
            stop_loss: None,
            take_profit: None,
            position_size: 0,
            requested_position_size: 8 * FIXED_SCALE,
            remaining_entry_quantity: 8 * FIXED_SCALE,
            remaining_position_size: 0,
            closed_position_size: 0,
            pnl_multiplier: FIXED_SCALE,
            pending_exit: None,
            entry_decision_index: 0,
            charged_entry_costs: [false; 5],
            charged_exit_costs: [false; 5],
            entry_lots: Vec::new(),
            observations: OrderObservations::default(),
        };
        let mut narrow = point(None, VolumeType::None);
        narrow.bid = Some(100 * FIXED_SCALE);
        narrow.ask = Some(102 * FIXED_SCALE);
        record_entry_spread_fill(&mut position, narrow, 2 * FIXED_SCALE)
            .expect("narrow spread is recorded");

        let mut wide = narrow;
        wide.ask = Some(104 * FIXED_SCALE);
        record_entry_spread_fill(&mut position, wide, 6 * FIXED_SCALE)
            .expect("wide spread is recorded");

        assert_eq!(position.observations.minimum_spread, Some(2 * FIXED_SCALE));
        assert_eq!(position.observations.maximum_spread, Some(4 * FIXED_SCALE));
        assert_eq!(
            position.observations.entry_spread_weighted
                / i128::from(position.observations.entry_spread_quantity),
            i128::from(3 * FIXED_SCALE + FIXED_SCALE / 2)
        );
        assert!(position.observations.has_observed_spread);
    }

    pub(super) fn config() -> BacktestRuntimeConfig {
        BacktestRuntimeConfig {
            from_timestamp_micros: 1,
            to_timestamp_micros: 2,
            manage_open_orders_until_timestamp_micros: 2,
            warmup_lookback: 200,
            active_from_minute: 0,
            active_until_minute: 1439,
            excluded_weekdays_mask: 0,
            initial_capital: Money::from_raw(1_000 * 100_000_000),
            quantity_step: Quantity::from_raw(1),
            minimum_quantity: Quantity::from_raw(1),
            quantity_multiplier: 100_000_000,
            pnl_per_price_unit: 100_000_000,
            initial_margin_rate: 0,
            partial_fill_enabled: false,
            partial_fill_mode: PartialFillMode::Fixed,
            partial_fill_ratio: 1.0,
            max_participation_rate: 0.1,
            cancel_unfilled_orders: false,
            slippage: SlippageConfig {
                enabled: false,
                mode: SlippageMode::Fixed,
                direction: SlippageDirection::AdverseOnly,
                distribution: SlippageDistribution::Uniform,
                pip_size: 0.0001,
                fixed_pips: 0.0,
                minimum_pips: 0.0,
                maximum_pips: 10.0,
                mean_pips: 0.0,
                standard_deviation_pips: 1.0,
                base_pips: 0.0,
                volatility_factor: 0.0,
                volume_impact_factor: 0.0,
                spread_factor: 0.0,
                random_seed: 1,
            },
            trade_costs_enabled: false,
            trade_costs: [TradeCostSetting::default(); 7],
            include_cash_flows: false,
        }
    }

    pub(super) fn point(volume: Option<i64>, volume_type: VolumeType) -> IntrabarPoint {
        IntrabarPoint {
            phase: super::PHASE_OPEN,
            mid: 100 * SCALE,
            open: 100 * SCALE,
            high: 110 * SCALE,
            low: 90 * SCALE,
            close: 105 * SCALE,
            mid_low: 95 * SCALE,
            midpoint: 100 * SCALE,
            mid_high: 105 * SCALE,
            bid: Some(100 * SCALE),
            ask: Some(100 * SCALE),
            bid_mid_low: None,
            bid_midpoint: None,
            bid_mid_high: None,
            ask_mid_low: None,
            ask_midpoint: None,
            ask_mid_high: None,
            source_high: 110 * SCALE,
            source_low: 90 * SCALE,
            volume,
            volume_type,
        }
    }

    fn lot_snapshot() -> MarketDataSnapshot {
        MarketDataSnapshot {
            market_pair_id: 14,
            base: "USD".to_string(),
            quote: "CAD".to_string(),
            timeframe_name: "1d".to_string(),
            quantity_unit: "lot".to_string(),
            contract_size: 100_000 * SCALE,
            tick_size: Price(SCALE / 100_000),
            tick_value: SnapshotMoney(SCALE),
            minimum_quantity: SnapshotQuantity(SCALE / 100),
            quantity_step: SnapshotQuantity(SCALE / 100),
            initial_margin_rate: 0,
            candles: Vec::new(),
            cash_flows: Vec::new(),
            strategy_cash_flows: Vec::new(),
            related_pairs: Vec::new(),
            fundamental_observations: Vec::new(),
            news_items: Vec::new(),
        }
    }

    fn entry_candle() -> Candle {
        Candle {
            open: None,
            high: None,
            low: None,
            close: None,
            bid_open: None,
            bid_high: None,
            bid_low: None,
            bid_close: None,
            ask_open: None,
            ask_high: None,
            ask_low: None,
            ask_close: None,
            volume: None,
            volume_type: VolumeType::None,
            timestamp: "2026-10-10 12:00:00".to_string(),
            timestamp_micros: 1,
            id: 1,
        }
    }

    #[test]
    fn validates_positive_fixed_point_contract_inputs() {
        assert_eq!(validate_config(&config()), Ok(()));
    }

    #[test]
    fn lot_pnl_multiplier_is_normalized_to_position_units() {
        let quantity_multiplier = 100_000 * SCALE;
        let pnl_per_lot = 100_000 * SCALE;
        let pnl_multiplier =
            divide_ratio(pnl_per_lot, quantity_multiplier).expect("valid contract multiplier");
        let stop_distance = SCALE / 1_000;
        let requested_quantity = quantity_multiplier;
        let requested_risk = fixed_product(stop_distance, requested_quantity, pnl_multiplier)
            .expect("risk calculation is within range");
        let realized_loss = calculate_profit_loss(
            100 * SCALE,
            100 * SCALE - stop_distance,
            requested_quantity,
            pnl_multiplier,
            true,
        )
        .expect("P/L calculation is within range");

        assert_eq!(pnl_multiplier, SCALE);
        assert_eq!(requested_risk, 100 * SCALE);
        assert_eq!(realized_loss.raw(), -100 * SCALE);
    }

    #[test]
    fn lot_quantity_is_stepped_before_contract_size_conversion() {
        let mut input = config();
        input.quantity_step = Quantity::from_raw(SCALE / 100);
        input.minimum_quantity = Quantity::from_raw(SCALE / 100);
        input.quantity_multiplier = 100_000 * SCALE;

        let strategy_quantity = normalize_strategy_quantity(1_554_300, &input)
            .expect("quantity normalization succeeds")
            .expect("quantity is above the minimum");
        let position_quantity = multiply_ratio(strategy_quantity, input.quantity_multiplier)
            .expect("position quantity is within range");

        assert_eq!(strategy_quantity, SCALE / 100);
        assert_eq!(position_quantity, 1_000 * SCALE);
    }

    #[test]
    fn lot_order_records_stepped_strategy_and_converted_position_quantities() {
        let mut input = config();
        input.quantity_step = Quantity::from_raw(SCALE / 100);
        input.minimum_quantity = Quantity::from_raw(SCALE / 100);
        input.quantity_multiplier = 100_000 * SCALE;
        input.pnl_per_price_unit = 100_000 * SCALE;
        let snapshot = lot_snapshot();
        let candle = entry_candle();
        let mut capital = input.initial_capital;
        let mut orders = Vec::new();
        let mut total_trade_costs = Money::ZERO;
        let mut random_state = 1;

        let outcome = create_entry(
            &snapshot,
            &input,
            &candle,
            point(None, VolumeType::None),
            StrategyDecision {
                signal: 1,
                stop_loss: Some(99 * SCALE),
                take_profit: Some(101 * SCALE),
                quantity: Some(1_554_300),
            },
            &mut capital,
            &mut orders,
            &mut total_trade_costs,
            &mut random_state,
        )
        .expect("lot quantity is normalized before entry");
        assert!(matches!(&outcome, EntryCreationOutcome::Open(_)));
        let EntryCreationOutcome::Open(position) = outcome else {
            return;
        };
        let order = orders.first().expect("entry order is recorded");

        assert_eq!(order.strategy_quantity, 0.01);
        assert_eq!(order.requested_position_size, 1_000.0);
        assert_eq!(position.requested_position_size, 1_000 * SCALE);
    }

    #[test]
    fn lot_quantity_below_minimum_is_rejected_before_unit_conversion() {
        let mut input = config();
        input.quantity_step = Quantity::from_raw(SCALE / 100);
        input.minimum_quantity = Quantity::from_raw(SCALE / 100);
        input.quantity_multiplier = 100_000 * SCALE;

        assert_eq!(normalize_strategy_quantity(SCALE / 200, &input), Ok(None));

        let snapshot = lot_snapshot();
        let candle = entry_candle();
        let mut capital = input.initial_capital;
        let mut orders = Vec::new();
        let mut total_trade_costs = Money::ZERO;
        let mut random_state = 1;
        let outcome = create_entry(
            &snapshot,
            &input,
            &candle,
            point(None, VolumeType::None),
            StrategyDecision {
                signal: 1,
                stop_loss: Some(99 * SCALE),
                take_profit: Some(101 * SCALE),
                quantity: Some(SCALE / 200),
            },
            &mut capital,
            &mut orders,
            &mut total_trade_costs,
            &mut random_state,
        )
        .expect("below-minimum quantity is a rejection outcome");

        assert!(matches!(
            outcome,
            EntryCreationOutcome::Rejected("below_minimum_quantity")
        ));
        assert!(orders.is_empty());
    }

    #[test]
    fn initial_partial_fill_below_minimum_rejects_the_order() {
        let mut input = config();
        input.quantity_step = Quantity::from_raw(SCALE / 100);
        input.minimum_quantity = Quantity::from_raw(SCALE / 100);
        input.quantity_multiplier = 100_000 * SCALE;
        input.partial_fill_enabled = true;
        input.partial_fill_ratio = 0.5;
        let snapshot = lot_snapshot();
        let candle = entry_candle();
        let mut capital = input.initial_capital;
        let mut orders = Vec::new();
        let mut total_trade_costs = Money::ZERO;
        let mut random_state = 1;

        let outcome = create_entry(
            &snapshot,
            &input,
            &candle,
            point(None, VolumeType::None),
            StrategyDecision {
                signal: 1,
                stop_loss: Some(99 * SCALE),
                take_profit: Some(101 * SCALE),
                quantity: Some(SCALE / 100),
            },
            &mut capital,
            &mut orders,
            &mut total_trade_costs,
            &mut random_state,
        )
        .expect("sub-minimum partial fill is an order outcome");

        assert!(matches!(
            outcome,
            EntryCreationOutcome::Rejected("partial_fill_below_minimum")
        ));
        assert!(orders.is_empty());
        assert_eq!(capital, input.initial_capital);
    }

    #[test]
    fn sub_minimum_follow_up_fill_cancels_remainder_but_preserves_prior_fill() {
        let mut input = config();
        input.quantity_step = Quantity::from_raw(SCALE / 100);
        input.minimum_quantity = Quantity::from_raw(SCALE / 100);
        input.quantity_multiplier = 100_000 * SCALE;
        input.partial_fill_enabled = true;
        input.partial_fill_ratio = 0.5;
        let snapshot = lot_snapshot();
        let candle = entry_candle();
        let mut capital = input.initial_capital;
        let mut orders = Vec::new();
        let mut total_trade_costs = Money::ZERO;
        let mut random_state = 1;
        let outcome = create_entry(
            &snapshot,
            &input,
            &candle,
            point(None, VolumeType::None),
            StrategyDecision {
                signal: 1,
                stop_loss: Some(99 * SCALE),
                take_profit: Some(101 * SCALE),
                quantity: Some(2 * SCALE / 100),
            },
            &mut capital,
            &mut orders,
            &mut total_trade_costs,
            &mut random_state,
        )
        .expect("minimum-sized initial fill is accepted");
        assert!(matches!(&outcome, EntryCreationOutcome::Open(_)));
        let EntryCreationOutcome::Open(mut position) = outcome else {
            return;
        };
        position.entry_decision_index = 0;
        orders
            .first_mut()
            .expect("entry order is recorded")
            .entry_decision_index = 0;
        let mut decisions = vec![make_decision_record(
            &snapshot,
            1,
            &candle,
            point(None, VolumeType::None),
            StrategyDecision {
                signal: 1,
                stop_loss: Some(99 * SCALE),
                take_profit: Some(101 * SCALE),
                quantity: Some(2 * SCALE / 100),
            },
            "partial",
        )];
        input.partial_fill_ratio = 0.25;
        let mut capacity =
            event_capacity(point(None, VolumeType::None), &input).expect("event capacity is valid");
        let next_fill = calculate_fill_quantity(
            position.requested_position_size,
            position.remaining_entry_quantity,
            &input,
            &mut capacity,
        )
        .expect("follow-up fill is valid");
        assert!(next_fill < minimum_position_quantity(&input).expect("minimum is convertible"));

        reject_pending_entry(
            &mut position,
            &mut orders,
            &mut decisions,
            "partial_fill_below_minimum",
        )
        .expect("sub-minimum remainder is rejected");

        assert_eq!(position.position_size, 1_000 * SCALE);
        assert_eq!(position.remaining_position_size, 1_000 * SCALE);
        assert_eq!(position.remaining_entry_quantity, 0);
        let order = orders.first().expect("entry order remains recorded");
        let decision = decisions.first().expect("entry decision remains recorded");
        assert_eq!(order.cancelled_entry_quantity, 1_000.0);
        assert_eq!(order.remaining_entry_quantity, 0.0);
        assert_eq!(decision.entry_order_status, "cancelled");
        assert_eq!(
            decision.entry_rejection_reason.as_deref(),
            Some("partial_fill_below_minimum")
        );
    }

    #[test]
    fn fixed_point_ratio_division_rounds_half_away_from_zero() {
        assert_eq!(divide_ratio(1, 2 * SCALE), Ok(1));
        assert_eq!(divide_ratio(-1, 2 * SCALE), Ok(-1));
    }

    #[test]
    fn rejects_inverted_timestamp_range() {
        let mut input = config();
        input.to_timestamp_micros = 0;
        assert_eq!(
            validate_config(&input),
            Err(RuntimeError::InvalidConfiguration(
                "Backtest runtime configuration contains invalid ranges or contract values."
            ))
        );
    }

    #[test]
    fn fixed_partial_fill_applies_ratio_to_requested_quantity_and_caps_remainder() {
        let mut input = config();
        input.partial_fill_enabled = true;
        input.partial_fill_ratio = 0.4;
        let mut capacity = None;
        let requested = 10 * SCALE;

        assert_eq!(
            calculate_fill_quantity(requested, requested, &input, &mut capacity),
            Ok(4 * SCALE)
        );
        assert_eq!(
            calculate_fill_quantity(requested, 6 * SCALE, &input, &mut capacity),
            Ok(4 * SCALE)
        );
        assert_eq!(
            calculate_fill_quantity(requested, 2 * SCALE, &input, &mut capacity),
            Ok(2 * SCALE)
        );
    }

    #[test]
    fn volume_partial_fill_consumes_only_candle_capacity() {
        let mut input = config();
        input.partial_fill_enabled = true;
        input.partial_fill_mode = PartialFillMode::Volume;
        input.max_participation_rate = 0.2;
        let current = point(Some(10 * SCALE), VolumeType::Traded);
        let mut capacity = event_capacity(current, &input).expect("capacity is valid");

        assert_eq!(capacity, Some(2 * SCALE));
        assert_eq!(
            calculate_fill_quantity(10 * SCALE, 10 * SCALE, &input, &mut capacity),
            Ok(2 * SCALE)
        );
        assert_eq!(capacity, Some(0));
    }

    #[test]
    fn adverse_fixed_slippage_adjusts_entry_price_by_pips() {
        let mut input = config().slippage;
        input.enabled = true;
        input.fixed_pips = 2.0;
        let mut random_state = 1;
        let execution_price = apply_slippage(
            point(None, VolumeType::None),
            100 * SCALE,
            SCALE,
            true,
            true,
            input,
            &mut random_state,
        )
        .expect("fixed slippage is valid");

        assert_eq!(execution_price, 100 * SCALE + 20_000);
    }

    #[test]
    fn fixed_order_cost_is_charged_once_and_percentage_cost_is_per_fill() {
        let mut input = config();
        input.trade_costs_enabled = true;
        input.quantity_multiplier = 100 * SCALE;
        let commission = input
            .trade_costs
            .get_mut(0)
            .expect("commission slot exists");
        *commission = TradeCostSetting {
            enabled: true,
            method: 0,
            rate: 2.5,
            applies_to: 0,
        };
        let exchange_fee = input
            .trade_costs
            .get_mut(1)
            .expect("exchange-fee slot exists");
        *exchange_fee = TradeCostSetting {
            enabled: true,
            method: 1,
            rate: 0.1,
            applies_to: 0,
        };
        let mut charged = [false; 5];

        let first = calculate_transaction_costs(&input, 100 * SCALE, 10 * SCALE, 1, &mut charged)
            .expect("costs are valid");
        let second = calculate_transaction_costs(&input, 100 * SCALE, 10 * SCALE, 1, &mut charged)
            .expect("costs are valid");

        assert_eq!(first.first().map(|value| value.raw()), Some(250_000_000));
        assert_eq!(first.get(1).map(|value| value.raw()), Some(100_000_000));
        assert_eq!(second.first().map(|value| value.raw()), Some(0));
        assert_eq!(second.get(1).map(|value| value.raw()), Some(100_000_000));
    }

    #[test]
    fn holding_cost_uses_consumed_notional_days() {
        let mut input = config();
        input.trade_costs_enabled = true;
        let borrow_fee = input
            .trade_costs
            .get_mut(5)
            .expect("borrow-fee slot exists");
        *borrow_fee = TradeCostSetting {
            enabled: true,
            method: 3,
            rate: 0.5,
            applies_to: 0,
        };
        let mut position = OpenPosition {
            order_index: 0,
            signal: 1,
            entry_price: 10 * SCALE,
            stop_loss: None,
            take_profit: None,
            position_size: 100 * SCALE,
            requested_position_size: 100 * SCALE,
            remaining_entry_quantity: 0,
            remaining_position_size: 100 * SCALE,
            closed_position_size: 0,
            pnl_multiplier: SCALE,
            pending_exit: None,
            entry_decision_index: 0,
            charged_entry_costs: [false; 5],
            charged_exit_costs: [false; 5],
            entry_lots: vec![EntryLot {
                quantity: 100 * SCALE,
                price: 10 * SCALE,
                timestamp_micros: 1,
            }],
            observations: super::OrderObservations::default(),
        };

        let costs = calculate_holding_costs(&mut position, &input, 100 * SCALE, 86_400_000_001)
            .expect("holding cost is valid");

        assert_eq!(costs.get(5).map(|value| value.raw()), Some(500_000_000));
        assert_eq!(position.entry_lots.first().map(|lot| lot.quantity), Some(0));
    }

    #[test]
    fn builds_intrabar_path_without_losing_candle_ohlc() {
        let candle = Candle {
            open: Some(Price(100 * SCALE)),
            high: Some(Price(110 * SCALE)),
            low: Some(Price(90 * SCALE)),
            close: Some(Price(105 * SCALE)),
            bid_open: None,
            bid_high: None,
            bid_low: None,
            bid_close: None,
            ask_open: None,
            ask_high: None,
            ask_low: None,
            ask_close: None,
            volume: None,
            volume_type: VolumeType::None,
            timestamp: "2026-10-09 12:00:00".to_string(),
            timestamp_micros: 1,
            id: 1,
        };
        let points = build_intrabar_points(&candle).expect("valid candle");

        assert_eq!(
            points.map(|point| point.phase),
            [
                super::PHASE_OPEN,
                super::PHASE_LOW,
                super::PHASE_MID_LOW,
                super::PHASE_MIDPOINT,
                super::PHASE_MID_HIGH,
                super::PHASE_HIGH,
                super::PHASE_CLOSE,
            ]
        );
        let first = points.first().copied().expect("intrabar path has an open");
        assert_eq!(first.open, 100 * SCALE);
        assert_eq!(first.high, 110 * SCALE);
        assert_eq!(first.low, 90 * SCALE);
        assert_eq!(first.close, 105 * SCALE);
        assert_eq!(first.midpoint, 100 * SCALE);
    }

    #[test]
    fn rejects_quote_interpolation_overflow() {
        let candle = Candle {
            open: Some(Price(i64::MAX)),
            high: Some(Price(i64::MAX)),
            low: Some(Price(i64::MAX)),
            close: Some(Price(i64::MAX)),
            bid_open: Some(Price(i64::MIN)),
            bid_high: Some(Price(i64::MIN)),
            bid_low: Some(Price(i64::MIN)),
            bid_close: Some(Price(i64::MIN)),
            ask_open: Some(Price(i64::MAX)),
            ask_high: Some(Price(i64::MAX)),
            ask_low: Some(Price(i64::MAX)),
            ask_close: Some(Price(i64::MAX)),
            volume: None,
            volume_type: VolumeType::None,
            timestamp: "2026-10-09 12:00:00".to_string(),
            timestamp_micros: 1,
            id: 1,
        };

        assert!(matches!(
            build_intrabar_points(&candle),
            Err(RuntimeError::NumericOverflow("quote spread"))
        ));
    }
}
