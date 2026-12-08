use std::collections::{HashMap, HashSet};

use chrono::NaiveDateTime;
use performance_metrics::kernel::config_input_parser::{Movement, PerformanceMetricsInput, Trade};
use performance_metrics::process::calculate_performance_metrics::{
    MetricsError, PerformanceMetrics, calculate_performance_metrics,
};
use serde_json::{Map, Value, json};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CombineOverallError {
    InvalidConfiguration,
    InvalidEvaluation,
    InvalidTrade,
    Overflow,
}

#[derive(Debug)]
struct Order {
    value: Value,
    pair: String,
    pair_run_id: u64,
    open_date: String,
    close_date: String,
    id: u64,
    requested_size: f64,
    requested_risk: f64,
    requested_margin: f64,
    initial_local_capital: f64,
    active_risk: f64,
    active_margin: f64,
    rejected: bool,
}

#[derive(Clone, Debug)]
struct Event {
    date: String,
    pair: String,
    order_id: u64,
    order_index: usize,
    fill_index: usize,
    sequence: u64,
    is_exit: bool,
    is_entry_fill: bool,
    is_cash_flow: bool,
    cash_flow_amount: f64,
}

#[derive(Debug)]
struct CashFlow {
    pair: String,
    order_id: u64,
    order_index: usize,
    date: String,
    amount: f64,
}

struct BuildResultInput<'a> {
    pair_runs: &'a mut [Value],
    configuration: &'a Value,
    market_type_name: &'a str,
    orders: &'a mut [Order],
    initial_capital: f64,
    ending_capital: f64,
    flows: &'a [CashFlow],
    include_decisions: bool,
}

pub fn combine_persisted_overall_evaluation(
    persisted_results_json: &str,
    configuration_json: &str,
    market_type_name: &str,
    include_decisions: bool,
) -> Result<Value, CombineOverallError> {
    if persisted_results_json.is_empty()
        || configuration_json.is_empty()
        || market_type_name.is_empty()
    {
        return Err(CombineOverallError::InvalidConfiguration);
    }

    // Parse persisted rows and run configuration before validating domain fields.
    let mut envelope: Value = serde_json::from_str(persisted_results_json)
        .map_err(|_| CombineOverallError::InvalidEvaluation)?;
    let configuration: Value = serde_json::from_str(configuration_json)
        .map_err(|_| CombineOverallError::InvalidConfiguration)?;
    if !envelope.is_object() || !configuration.is_object() {
        return Err(CombineOverallError::InvalidConfiguration);
    }

    // Validate portfolio mode and select the capital model.
    if text(
        configuration.get("decision_mode"),
        "decision_mode",
        "",
        CombineOverallError::InvalidConfiguration,
    )? == "portfolio_target"
        || configuration.get("max_gross_leverage").is_some()
    {
        return Err(CombineOverallError::InvalidConfiguration);
    }
    let capital_mode = text(
        configuration.get("capital_mode"),
        "capital_mode",
        "separate",
        CombineOverallError::InvalidConfiguration,
    )?;
    if capital_mode != "shared" && capital_mode != "separate" {
        return Err(CombineOverallError::InvalidConfiguration);
    }
    let configured_initial =
        configuration_number(configuration.get("initial_capital"), "initial_capital", 0.0)?;

    // Validate each persisted pair and collect its orders before capital allocation.
    let mut orders = Vec::new();
    let mut order_indices = HashMap::new();
    {
        let pair_runs = envelope
            .get_mut("pair_runs")
            .and_then(Value::as_array_mut)
            .filter(|pair_runs| !pair_runs.is_empty())
            .ok_or(CombineOverallError::InvalidEvaluation)?;
        for pair_run in pair_runs.iter_mut() {
            let pair_run_id = identifier(pair_run, "id", CombineOverallError::InvalidEvaluation)?;
            let pair = text(
                pair_run.get("pair_name"),
                "pair_name",
                "",
                CombineOverallError::InvalidEvaluation,
            )?;
            let result = pair_run
                .get_mut("result")
                .filter(|result| result.is_object())
                .ok_or(CombineOverallError::InvalidEvaluation)?;
            let pair_orders = result
                .get_mut("order_history")
                .and_then(Value::as_array_mut)
                .ok_or(CombineOverallError::InvalidEvaluation)?;

            for raw_order in pair_orders.drain(..) {
                let order = parse_order(raw_order, &pair, pair_run_id)?;
                let index = orders.len();
                if order_indices
                    .insert((order.pair_run_id, order.id), index)
                    .is_some()
                {
                    return Err(CombineOverallError::InvalidTrade);
                }
                orders.push(order);
            }
        }
    }

    // Reconstruct cash-flow and execution events from the validated pair results.
    let cash_flows = build_cash_flows(&envelope, &order_indices, &orders)?;
    let events = append_events(&orders, &cash_flows)?;

    // Apply the configured separate-account or shared-capital model.
    let pair_runs = envelope
        .get("pair_runs")
        .and_then(Value::as_array)
        .ok_or(CombineOverallError::InvalidEvaluation)?;
    let initial_capital = if capital_mode == "separate" {
        let mut total = 0.0;
        for pair_run in pair_runs.iter() {
            let result = pair_run
                .get("result")
                .ok_or(CombineOverallError::InvalidEvaluation)?;
            total += number(
                result.get("initial_capital"),
                "initial_capital",
                configured_initial,
                CombineOverallError::InvalidEvaluation,
            )?;
        }
        finite(total)?;
        total
    } else {
        configured_initial
    };
    let ending_capital = if capital_mode == "separate" {
        apply_separate_capital(&mut orders, events, initial_capital)?
    } else {
        apply_shared_capital(&mut orders, events, initial_capital, &configuration)?
    };

    // Serialize the combined result and compute its performance metrics.
    let pair_runs = envelope
        .get_mut("pair_runs")
        .and_then(Value::as_array_mut)
        .ok_or(CombineOverallError::InvalidEvaluation)?;
    let result = build_result(BuildResultInput {
        pair_runs,
        configuration: &configuration,
        market_type_name,
        orders: &mut orders,
        initial_capital,
        ending_capital,
        flows: &cash_flows,
        include_decisions,
    })?;
    let metrics = calculate_metrics(&result, initial_capital)?;
    let successful_pair_count =
        u64::try_from(pair_runs.len()).map_err(|_| CombineOverallError::Overflow)?;
    Ok(json!({
        "result": result,
        "successful_pair_count": successful_pair_count,
        "performance_metrics": metrics,
    }))
}

fn object_mut(value: &mut Value) -> Result<&mut Map<String, Value>, CombineOverallError> {
    value
        .as_object_mut()
        .ok_or(CombineOverallError::InvalidEvaluation)
}

fn set(value: &mut Value, field: &str, replacement: Value) -> Result<(), CombineOverallError> {
    object_mut(value)?.insert(field.to_owned(), replacement);
    Ok(())
}

fn number(
    value: Option<&Value>,
    field: &str,
    fallback: f64,
    error: CombineOverallError,
) -> Result<f64, CombineOverallError> {
    let Some(value) = value.filter(|value| !value.is_null()) else {
        return Ok(fallback);
    };
    let result = value.as_f64().ok_or(error)?;
    if !result.is_finite() {
        return Err(error);
    }
    let _ = field;
    Ok(result)
}

fn required_number(
    value: &Value,
    field: &str,
    error: CombineOverallError,
) -> Result<f64, CombineOverallError> {
    let result = number(value.get(field), field, f64::NAN, error)?;
    if !result.is_finite() {
        return Err(error);
    }
    Ok(result)
}

fn configuration_number(
    value: Option<&Value>,
    field: &str,
    fallback: f64,
) -> Result<f64, CombineOverallError> {
    let Some(value) = value.filter(|value| !value.is_null()) else {
        return Ok(fallback);
    };
    let parsed = if let Some(number) = value.as_f64() {
        number
    } else if let Some(encoded) = value.as_str() {
        encoded
            .parse::<f64>()
            .map_err(|_| CombineOverallError::InvalidConfiguration)?
    } else {
        return Err(CombineOverallError::InvalidConfiguration);
    };
    if !parsed.is_finite() {
        return Err(CombineOverallError::InvalidConfiguration);
    }
    let _ = field;
    Ok(parsed)
}

fn text(
    value: Option<&Value>,
    field: &str,
    fallback: &str,
    error: CombineOverallError,
) -> Result<String, CombineOverallError> {
    match value {
        None | Some(Value::Null) => Ok(fallback.to_owned()),
        Some(Value::String(value)) => Ok(value.clone()),
        _ => {
            let _ = field;
            Err(error)
        }
    }
}

fn flag(value: Option<&Value>, error: CombineOverallError) -> Result<bool, CombineOverallError> {
    match value {
        None | Some(Value::Null) => Ok(false),
        Some(Value::Bool(value)) => Ok(*value),
        _ => Err(error),
    }
}

fn filter_boolean(value: Option<&Value>) -> bool {
    match value {
        None | Some(Value::Null) => false,
        Some(Value::Bool(value)) => *value,
        Some(Value::Number(_)) => value
            .and_then(Value::as_f64)
            .is_some_and(|number| number != 0.0),
        Some(Value::String(value)) => matches!(
            value.to_ascii_lowercase().as_str(),
            "1" | "true" | "on" | "yes"
        ),
        _ => false,
    }
}

fn identifier(
    value: &Value,
    field: &str,
    error: CombineOverallError,
) -> Result<u64, CombineOverallError> {
    let id = value
        .get(field)
        .and_then(Value::as_u64)
        .filter(|id| *id > 0)
        .ok_or(error)?;
    Ok(id)
}

fn finite(value: f64) -> Result<f64, CombineOverallError> {
    if value.is_finite() {
        Ok(value)
    } else {
        Err(CombineOverallError::Overflow)
    }
}

fn json_number(value: f64) -> Result<Value, CombineOverallError> {
    serde_json::Number::from_f64(finite(value)?)
        .map(Value::Number)
        .ok_or(CombineOverallError::Overflow)
}

fn optional_number(
    value: &Value,
    field: &str,
    fallback: f64,
    error: CombineOverallError,
) -> Result<f64, CombineOverallError> {
    number(value.get(field), field, fallback, error)
}

fn positive_number(value: &Value, field: &str) -> Result<f64, CombineOverallError> {
    let result = required_number(value, field, CombineOverallError::InvalidTrade)?;
    if result <= 0.0 {
        return Err(CombineOverallError::InvalidTrade);
    }
    Ok(result)
}

fn nonnegative_number(value: &Value, field: &str) -> Result<f64, CombineOverallError> {
    let result = optional_number(value, field, 0.0, CombineOverallError::InvalidTrade)?;
    if result < 0.0 {
        return Err(CombineOverallError::InvalidTrade);
    }
    Ok(result)
}

fn validate_optional_number(value: &Value, field: &str) -> Result<(), CombineOverallError> {
    if value.get(field).is_some_and(|field| !field.is_null()) {
        let _ = number(
            value.get(field),
            field,
            0.0,
            CombineOverallError::InvalidTrade,
        )?;
    }
    Ok(())
}

fn validate_optional_text(value: &Value, field: &str) -> Result<(), CombineOverallError> {
    if value
        .get(field)
        .is_some_and(|field| !field.is_null() && !field.is_string())
    {
        return Err(CombineOverallError::InvalidTrade);
    }
    Ok(())
}

fn optional_date(value: &Value, field: &str) -> Result<String, CombineOverallError> {
    let result = text(
        value.get(field),
        field,
        "",
        CombineOverallError::InvalidTrade,
    )?;
    if !result.is_empty() && result.len() < 19 {
        return Err(CombineOverallError::InvalidTrade);
    }
    Ok(result)
}

fn timestamp_micros(value: &str) -> Result<i64, CombineOverallError> {
    let timestamp = value
        .get(..19)
        .ok_or(CombineOverallError::InvalidTrade)?
        .replace('T', " ");
    let parsed = NaiveDateTime::parse_from_str(&timestamp, "%Y-%m-%d %H:%M:%S")
        .map_err(|_| CombineOverallError::InvalidTrade)?;

    // Truncate fractional seconds to microsecond precision.
    let mut fractional_micros = 0_i64;
    let mut digits = 0_u32;
    if value.as_bytes().get(19) == Some(&b'.') {
        for digit in value
            .as_bytes()
            .iter()
            .skip(20)
            .take_while(|digit| digit.is_ascii_digit())
            .take(6)
        {
            fractional_micros = fractional_micros
                .checked_mul(10)
                .and_then(|current| current.checked_add(i64::from(*digit - b'0')))
                .ok_or(CombineOverallError::Overflow)?;
            digits += 1;
        }
    }
    while digits < 6 {
        fractional_micros = fractional_micros
            .checked_mul(10)
            .ok_or(CombineOverallError::Overflow)?;
        digits += 1;
    }

    parsed
        .and_utc()
        .timestamp_micros()
        .checked_add(fractional_micros)
        .ok_or(CombineOverallError::Overflow)
}

fn sum_costs(costs: Option<&Value>) -> Result<f64, CombineOverallError> {
    let Some(costs) = costs.filter(|costs| !costs.is_null()) else {
        return Ok(0.0);
    };
    let costs = costs.as_object().ok_or(CombineOverallError::InvalidTrade)?;
    let mut total = 0.0;
    for (name, value) in costs {
        total += number(Some(value), name, 0.0, CombineOverallError::InvalidTrade)?;
        finite(total)?;
    }
    Ok(total)
}

fn validate_costs(value: &Value) -> Result<(), CombineOverallError> {
    if let Some(costs) = value.get("trade_costs").filter(|costs| !costs.is_null()) {
        let _ = sum_costs(Some(costs))?;
    }
    Ok(())
}

fn validate_extreme(value: &Value, field: &str) -> Result<(), CombineOverallError> {
    let Some(extreme) = value.get(field).filter(|extreme| !extreme.is_null()) else {
        return Ok(());
    };
    if !extreme.is_object() {
        return Err(CombineOverallError::InvalidTrade);
    }
    let _ = required_number(extreme, "price", CombineOverallError::InvalidTrade)?;
    validate_optional_text(extreme, "date")?;
    validate_optional_text(extreme, "source")?;
    validate_optional_number(extreme, "distance")?;
    Ok(())
}

fn validate_order_fills(value: &Value, exits: bool) -> Result<(), CombineOverallError> {
    let field = if exits { "exit_fills" } else { "entry_fills" };
    let Some(fills) = value.get(field).filter(|fills| !fills.is_null()) else {
        return Ok(());
    };
    let fills = fills.as_array().ok_or(CombineOverallError::InvalidTrade)?;
    for fill in fills {
        if !fill.is_object() {
            return Err(CombineOverallError::InvalidTrade);
        }
        for field in [
            "quantity",
            "price",
            "requested_quantity",
            "remaining_quantity",
            "fill_ratio",
        ] {
            validate_optional_number(fill, field)?;
        }
        for field in ["date", "source", "status"] {
            validate_optional_text(fill, field)?;
        }
        if exits {
            for field in ["profit_loss", "capital_after", "gross_profit_loss"] {
                validate_optional_number(fill, field)?;
            }
            validate_optional_text(fill, "reason")?;
        }
        let date = optional_date(fill, "date")?;
        if !date.is_empty() {
            let _ = timestamp_micros(&date)?;
        }
        validate_costs(fill)?;
    }
    Ok(())
}

fn parse_order(
    mut value: Value,
    pair: &str,
    pair_run_id: u64,
) -> Result<Order, CombineOverallError> {
    if !value.is_object() {
        return Err(CombineOverallError::InvalidTrade);
    }

    // Validate identifiers, dates, sizing, and strategy fields before mutation.
    let id = identifier(&value, "id", CombineOverallError::InvalidTrade)?;
    let open_date = optional_date(&value, "open_date")?;
    if open_date.is_empty() || pair.is_empty() {
        return Err(CombineOverallError::InvalidTrade);
    }
    let _ = timestamp_micros(&open_date)?;
    let close_date = optional_date(&value, "close_date")?;
    if !close_date.is_empty() {
        let _ = timestamp_micros(&close_date)?;
    }
    let requested_size = positive_number(&value, "requested_position_size")?;
    let requested_risk = positive_number(&value, "requested_risk_amount")?;
    let requested_margin = nonnegative_number(&value, "requested_initial_margin")?;
    let initial_local_capital = positive_number(&value, "capital_at_open")?;
    let signal = text(
        value.get("signal"),
        "signal",
        "",
        CombineOverallError::InvalidTrade,
    )?;
    let quantity_unit = text(
        value.get("quantity_unit"),
        "quantity_unit",
        "",
        CombineOverallError::InvalidTrade,
    )?;
    let _ = positive_number(&value, "quantity_multiplier")?;
    let _ = positive_number(&value, "pnl_multiplier")?;
    let _ = positive_number(&value, "strategy_quantity")?;
    let _ = required_number(&value, "entry_price", CombineOverallError::InvalidTrade)?;
    let _ = required_number(&value, "stop_loss", CombineOverallError::InvalidTrade)?;
    let _ = required_number(&value, "take_profit", CombineOverallError::InvalidTrade)?;
    let entry_type = text(
        value.get("entry_order_type"),
        "entry_order_type",
        "",
        CombineOverallError::InvalidTrade,
    )?;
    let entry_status = text(
        value.get("entry_status"),
        "entry_status",
        "filled",
        CombineOverallError::InvalidTrade,
    )?;
    let exit_status = text(
        value.get("exit_status"),
        "exit_status",
        "not_requested",
        CombineOverallError::InvalidTrade,
    )?;
    let requested_entry_price = value
        .get("requested_entry_price")
        .filter(|price| !price.is_null());
    let valid_entry_status = matches!(
        entry_status.as_str(),
        "pending" | "partially_filled" | "filled" | "cancelled"
    );
    let valid_exit_status = matches!(
        exit_status.as_str(),
        "not_requested" | "pending" | "partially_filled" | "filled" | "cancelled"
    );
    if !matches!(signal.as_str(), "long" | "short")
        || !matches!(quantity_unit.as_str(), "units" | "contract" | "lot")
        || (!entry_type.is_empty() && !matches!(entry_type.as_str(), "market" | "limit"))
        || ((entry_type == "limit") != requested_entry_price.is_some())
        || !valid_entry_status
        || !valid_exit_status
    {
        return Err(CombineOverallError::InvalidTrade);
    }
    if requested_entry_price.is_some() {
        let requested_price = positive_number(&value, "requested_entry_price")?;
        if requested_price <= 0.0 {
            return Err(CombineOverallError::InvalidTrade);
        }
    }

    // Validate persisted accounting fields and detailed fill records.
    for field in [
        "risk_amount",
        "cancelled_entry_quantity",
        "position_size",
        "remaining_entry_quantity",
        "remaining_position_size",
        "closed_position_size",
        "cancelled_exit_quantity",
    ] {
        let _ = nonnegative_number(&value, field)?;
    }
    for field in [
        "profit_loss",
        "realized_profit_loss",
        "gross_realized_profit_loss",
        "capital_after_close",
    ] {
        validate_optional_number(&value, field)?;
    }
    for field in [
        "entry_price_source",
        "close_reason",
        "portfolio_rejection_reason",
        "decision_date",
    ] {
        validate_optional_text(&value, field)?;
    }
    let decision_date = optional_date(&value, "decision_date")?;
    if !decision_date.is_empty() {
        let _ = timestamp_micros(&decision_date)?;
    }
    for field in [
        "closest_to_stop_loss",
        "closest_to_take_profit",
        "adverse_extreme",
        "favorable_extreme",
    ] {
        validate_extreme(&value, field)?;
    }
    validate_costs(&value)?;
    validate_order_fills(&value, false)?;
    validate_order_fills(&value, true)?;
    let rejected = flag(
        value.get("portfolio_entry_rejected"),
        CombineOverallError::InvalidTrade,
    )?;

    // Normalize absent fill arrays so later allocation uses one representation.
    if value.get("entry_fills").is_none() {
        set(&mut value, "entry_fills", json!([]))?;
    }
    if value.get("exit_fills").is_none() {
        set(&mut value, "exit_fills", json!([]))?;
    }

    Ok(Order {
        value,
        pair: pair.to_owned(),
        pair_run_id,
        open_date,
        close_date,
        id,
        requested_size,
        requested_risk,
        requested_margin,
        initial_local_capital,
        active_risk: 0.0,
        active_margin: 0.0,
        rejected,
    })
}

fn build_cash_flows(
    envelope: &Value,
    order_indices: &HashMap<(u64, u64), usize>,
    orders: &[Order],
) -> Result<Vec<CashFlow>, CombineOverallError> {
    let pair_runs = envelope
        .get("pair_runs")
        .and_then(Value::as_array)
        .ok_or(CombineOverallError::InvalidEvaluation)?;
    let mut flows = Vec::new();
    for pair_run in pair_runs {
        let pair_run_id = identifier(pair_run, "id", CombineOverallError::InvalidEvaluation)?;
        let pair = text(
            pair_run.get("pair_name"),
            "pair_name",
            "",
            CombineOverallError::InvalidEvaluation,
        )?;
        let result = pair_run
            .get("result")
            .filter(|result| result.is_object())
            .ok_or(CombineOverallError::InvalidEvaluation)?;
        let Some(raw_flows) = result.get("cash_flows").filter(|flows| !flows.is_null()) else {
            continue;
        };
        let raw_flows = raw_flows
            .as_array()
            .ok_or(CombineOverallError::InvalidEvaluation)?;
        for flow in raw_flows {
            let order_id = identifier(flow, "order_id", CombineOverallError::InvalidEvaluation)?;
            let date = text(
                flow.get("recognized_at"),
                "recognized_at",
                "",
                CombineOverallError::InvalidEvaluation,
            )?;
            if date.is_empty() {
                return Err(CombineOverallError::InvalidEvaluation);
            }
            let amount = required_number(flow, "amount", CombineOverallError::InvalidEvaluation)?;
            let order_index = order_indices
                .get(&(pair_run_id, order_id))
                .copied()
                .filter(|index| *index < orders.len())
                .ok_or(CombineOverallError::InvalidEvaluation)?;
            flows.push(CashFlow {
                pair: pair.clone(),
                order_id,
                order_index,
                date,
                amount,
            });
        }
    }
    Ok(flows)
}

fn append_event(
    events: &mut Vec<Event>,
    sequence: &mut u64,
    mut event: Event,
) -> Result<(), CombineOverallError> {
    event.sequence = *sequence;
    events.push(event);
    *sequence = sequence
        .checked_add(1)
        .ok_or(CombineOverallError::Overflow)?;
    Ok(())
}

fn append_events(
    orders: &[Order],
    cash_flows: &[CashFlow],
) -> Result<Vec<Event>, CombineOverallError> {
    let mut events = Vec::new();
    let mut sequence = 0_u64;
    for (order_index, order) in orders.iter().enumerate() {
        if order.rejected {
            continue;
        }
        append_event(
            &mut events,
            &mut sequence,
            Event {
                date: order.open_date.clone(),
                pair: order.pair.clone(),
                order_id: order.id,
                order_index,
                fill_index: 0,
                sequence: 0,
                is_exit: false,
                is_entry_fill: false,
                is_cash_flow: false,
                cash_flow_amount: 0.0,
            },
        )?;
        let entry_fills = order
            .value
            .get("entry_fills")
            .and_then(Value::as_array)
            .ok_or(CombineOverallError::InvalidTrade)?;
        for (fill_index, fill) in entry_fills.iter().enumerate() {
            let date = optional_date(fill, "date")?;
            if !date.is_empty() {
                append_event(
                    &mut events,
                    &mut sequence,
                    Event {
                        date,
                        pair: order.pair.clone(),
                        order_id: order.id,
                        order_index,
                        fill_index,
                        sequence: 0,
                        is_exit: false,
                        is_entry_fill: true,
                        is_cash_flow: false,
                        cash_flow_amount: 0.0,
                    },
                )?;
            }
        }
        let exit_fills = order
            .value
            .get("exit_fills")
            .and_then(Value::as_array)
            .ok_or(CombineOverallError::InvalidTrade)?;
        for (fill_index, fill) in exit_fills.iter().enumerate() {
            let date = optional_date(fill, "date")?;
            let has_profit_loss = fill
                .get("profit_loss")
                .is_some_and(|profit_loss| !profit_loss.is_null());
            if !date.is_empty() && has_profit_loss {
                append_event(
                    &mut events,
                    &mut sequence,
                    Event {
                        date,
                        pair: order.pair.clone(),
                        order_id: order.id,
                        order_index,
                        fill_index,
                        sequence: 0,
                        is_exit: true,
                        is_entry_fill: false,
                        is_cash_flow: false,
                        cash_flow_amount: 0.0,
                    },
                )?;
            }
        }
        if exit_fills.is_empty()
            && !order.close_date.is_empty()
            && order
                .value
                .get("profit_loss")
                .is_some_and(|profit_loss| !profit_loss.is_null())
        {
            append_event(
                &mut events,
                &mut sequence,
                Event {
                    date: order.close_date.clone(),
                    pair: order.pair.clone(),
                    order_id: order.id,
                    order_index,
                    fill_index: 0,
                    sequence: 0,
                    is_exit: true,
                    is_entry_fill: false,
                    is_cash_flow: false,
                    cash_flow_amount: 0.0,
                },
            )?;
        }
    }
    for flow in cash_flows {
        append_event(
            &mut events,
            &mut sequence,
            Event {
                date: flow.date.clone(),
                pair: flow.pair.clone(),
                order_id: flow.order_id,
                order_index: flow.order_index,
                fill_index: 0,
                sequence: 0,
                is_exit: true,
                is_entry_fill: false,
                is_cash_flow: true,
                cash_flow_amount: flow.amount,
            },
        )?;
    }
    Ok(events)
}

fn set_fill_capital(
    order: &mut Order,
    fill_index: usize,
    capital: f64,
    is_last_fill: bool,
) -> Result<(), CombineOverallError> {
    let fills = order
        .value
        .get_mut("exit_fills")
        .and_then(Value::as_array_mut)
        .ok_or(CombineOverallError::InvalidTrade)?;
    let fill = fills
        .get_mut(fill_index)
        .ok_or(CombineOverallError::InvalidTrade)?;
    set(fill, "capital_after", json_number(capital)?)?;
    if is_last_fill {
        set(
            &mut order.value,
            "capital_after_close",
            json_number(capital)?,
        )?;
    }
    Ok(())
}

fn set_order_capital(order: &mut Order, capital: f64) -> Result<(), CombineOverallError> {
    set(
        &mut order.value,
        "capital_after_close",
        json_number(capital)?,
    )
}

fn apply_separate_capital(
    orders: &mut [Order],
    mut events: Vec<Event>,
    initial_capital: f64,
) -> Result<f64, CombineOverallError> {
    // Apply exits, entries, and cash flows chronologically within independent accounts.
    events.sort_by(|left, right| {
        (&left.date, &left.pair, left.order_id, left.sequence).cmp(&(
            &right.date,
            &right.pair,
            right.order_id,
            right.sequence,
        ))
    });
    let mut capital = initial_capital;
    for event in events {
        let order = orders
            .get_mut(event.order_index)
            .ok_or(CombineOverallError::InvalidTrade)?;
        if event.is_cash_flow {
            if !order.rejected {
                capital = finite(capital + event.cash_flow_amount)?;
            }
            continue;
        }
        if !event.is_exit {
            if !event.is_entry_fill {
                continue;
            }
            let fill = order
                .value
                .get("entry_fills")
                .and_then(Value::as_array)
                .and_then(|fills| fills.get(event.fill_index))
                .ok_or(CombineOverallError::InvalidTrade)?;
            capital = finite(capital - sum_costs(fill.get("trade_costs"))?)?;
            continue;
        }

        let exit_fills = order
            .value
            .get("exit_fills")
            .and_then(Value::as_array)
            .ok_or(CombineOverallError::InvalidTrade)?;
        if event.fill_index < exit_fills.len() {
            let fill = exit_fills
                .get(event.fill_index)
                .ok_or(CombineOverallError::InvalidTrade)?;
            capital = finite(
                capital
                    + optional_number(fill, "profit_loss", 0.0, CombineOverallError::InvalidTrade)?,
            )?;
            let is_last_fill =
                !order.close_date.is_empty() && event.fill_index + 1 == exit_fills.len();
            set_fill_capital(order, event.fill_index, capital, is_last_fill)?;
        } else {
            capital = finite(
                capital
                    + optional_number(
                        &order.value,
                        "profit_loss",
                        0.0,
                        CombineOverallError::InvalidTrade,
                    )?,
            )?;
            set_order_capital(order, capital)?;
        }
    }
    finite(capital)
}

fn per_order_cost_components(configuration: &Value) -> HashSet<String> {
    let Some(costs) = configuration
        .get("trade_costs")
        .filter(|costs| costs.is_object())
    else {
        return HashSet::new();
    };
    if !filter_boolean(costs.get("enabled")) {
        return HashSet::new();
    }
    let components = costs.get("components").unwrap_or(costs);
    let Some(components) = components.as_object() else {
        return HashSet::new();
    };
    components
        .iter()
        .filter_map(|(name, component)| {
            if filter_boolean(component.get("enabled"))
                && component.get("method").and_then(Value::as_str) == Some("per_order")
            {
                Some(name.clone())
            } else {
                None
            }
        })
        .collect()
}

fn scale_costs(
    costs: &mut Value,
    factor: f64,
    per_order_costs: &HashSet<String>,
) -> Result<(), CombineOverallError> {
    let Some(costs) = costs.as_object_mut() else {
        return Ok(());
    };
    for (component, amount) in costs.iter_mut() {
        if !per_order_costs.contains(component) {
            let scaled = number(
                Some(amount),
                component,
                0.0,
                CombineOverallError::InvalidTrade,
            )? * factor;
            *amount = json_number(scaled)?;
        }
    }
    Ok(())
}

fn scale_fills(
    fills: &mut Value,
    factor: f64,
    per_order_costs: &HashSet<String>,
    exits: bool,
) -> Result<(), CombineOverallError> {
    let fills = fills
        .as_array_mut()
        .ok_or(CombineOverallError::InvalidTrade)?;
    for fill in fills {
        if !fill.is_object() {
            return Err(CombineOverallError::InvalidTrade);
        }
        for field in ["quantity", "requested_quantity", "remaining_quantity"] {
            if fill.get(field).is_some_and(|value| !value.is_null()) {
                let scaled =
                    required_number(fill, field, CombineOverallError::InvalidTrade)? * factor;
                set(fill, field, json_number(scaled)?)?;
            }
        }
        if let Some(costs) = fill.get("trade_costs").filter(|costs| !costs.is_null()) {
            let mut scaled_costs = costs.clone();
            scale_costs(&mut scaled_costs, factor, per_order_costs)?;
            set(fill, "trade_costs", scaled_costs)?;
        }
        if exits {
            let gross = fill
                .get("gross_profit_loss")
                .filter(|value| !value.is_null());
            let profit_loss = fill.get("profit_loss").filter(|value| !value.is_null());
            if let Some(gross) = gross {
                let scaled_gross = number(
                    Some(gross),
                    "gross_profit_loss",
                    0.0,
                    CombineOverallError::InvalidTrade,
                )? * factor;
                let scaled_net = scaled_gross - sum_costs(fill.get("trade_costs"))?;
                let has_profit_loss = profit_loss.is_some();
                set(fill, "gross_profit_loss", json_number(scaled_gross)?)?;
                if has_profit_loss {
                    set(fill, "profit_loss", json_number(scaled_net)?)?;
                }
            } else if let Some(profit_loss) = profit_loss {
                let scaled = number(
                    Some(profit_loss),
                    "profit_loss",
                    0.0,
                    CombineOverallError::InvalidTrade,
                )? * factor;
                set(fill, "profit_loss", json_number(scaled)?)?;
            }
        }
    }
    Ok(())
}

fn normalize_order(order: &mut Order) -> Result<(), CombineOverallError> {
    let size = optional_number(
        &order.value,
        "position_size",
        0.0,
        CombineOverallError::InvalidTrade,
    )?;
    let closed_size = optional_number(
        &order.value,
        "closed_position_size",
        0.0,
        CombineOverallError::InvalidTrade,
    )?;
    let allocation_factor = optional_number(
        &order.value,
        "portfolio_allocation_factor",
        1.0,
        CombineOverallError::InvalidTrade,
    )?;
    let remaining_entry = optional_number(
        &order.value,
        "remaining_entry_quantity",
        0.0,
        CombineOverallError::InvalidTrade,
    )?;
    let remaining_position = optional_number(
        &order.value,
        "remaining_position_size",
        0.0,
        CombineOverallError::InvalidTrade,
    )?;
    set(&mut order.value, "pair", Value::String(order.pair.clone()))?;
    set(
        &mut order.value,
        "portfolio_allocated_initial_margin",
        json_number(order.requested_margin * allocation_factor)?,
    )?;
    set(
        &mut order.value,
        "entry_requested_quantity",
        json_number(order.requested_size)?,
    )?;
    set(
        &mut order.value,
        "entry_filled_quantity",
        json_number(size)?,
    )?;
    set(
        &mut order.value,
        "entry_remaining_quantity",
        json_number(remaining_entry)?,
    )?;
    set(
        &mut order.value,
        "entry_fill_ratio",
        json_number(if order.requested_size > 0.0 {
            (size / order.requested_size).min(1.0)
        } else {
            0.0
        })?,
    )?;
    set(
        &mut order.value,
        "exit_filled_quantity",
        json_number(closed_size)?,
    )?;
    set(
        &mut order.value,
        "exit_remaining_quantity",
        json_number(remaining_position)?,
    )?;
    set(
        &mut order.value,
        "exit_fill_ratio",
        json_number(if size > 0.0 {
            (closed_size / size).min(1.0)
        } else {
            0.0
        })?,
    )?;
    if order.value.get("entry_fills").is_none() {
        set(&mut order.value, "entry_fills", json!([]))?;
    }
    if order.value.get("exit_fills").is_none() {
        set(&mut order.value, "exit_fills", json!([]))?;
    }
    Ok(())
}

fn allocate_order(
    order: &mut Order,
    factor: f64,
    demand: f64,
    allocated_risk: f64,
    capital: f64,
    per_order_costs: &HashSet<String>,
) -> Result<(), CombineOverallError> {
    let current_costs = order
        .value
        .get("trade_costs")
        .cloned()
        .unwrap_or_else(|| json!({}));
    let mut scaled_costs = current_costs.clone();
    scale_costs(&mut scaled_costs, factor, per_order_costs)?;
    let gross = optional_number(
        &order.value,
        "gross_realized_profit_loss",
        optional_number(
            &order.value,
            "realized_profit_loss",
            0.0,
            CombineOverallError::InvalidTrade,
        )? + sum_costs(order.value.get("trade_costs"))?,
        CombineOverallError::InvalidTrade,
    )? * factor;
    let net = gross - sum_costs(Some(&scaled_costs))?;
    for field in [
        "position_size",
        "risk_amount",
        "remaining_entry_quantity",
        "remaining_position_size",
        "closed_position_size",
        "cancelled_entry_quantity",
        "cancelled_exit_quantity",
    ] {
        let value =
            optional_number(&order.value, field, 0.0, CombineOverallError::InvalidTrade)? * factor;
        set(&mut order.value, field, json_number(value)?)?;
    }
    set(
        &mut order.value,
        "gross_realized_profit_loss",
        json_number(gross)?,
    )?;
    set(&mut order.value, "realized_profit_loss", json_number(net)?)?;
    set(&mut order.value, "trade_costs", scaled_costs)?;
    if order
        .value
        .get("profit_loss")
        .is_some_and(|value| !value.is_null())
    {
        set(&mut order.value, "profit_loss", json_number(net)?)?;
    }
    let mut entry_fills = order
        .value
        .get("entry_fills")
        .cloned()
        .ok_or(CombineOverallError::InvalidTrade)?;
    let mut exit_fills = order
        .value
        .get("exit_fills")
        .cloned()
        .ok_or(CombineOverallError::InvalidTrade)?;
    scale_fills(&mut entry_fills, factor, per_order_costs, false)?;
    scale_fills(&mut exit_fills, factor, per_order_costs, true)?;
    set(&mut order.value, "entry_fills", entry_fills)?;
    set(&mut order.value, "exit_fills", exit_fills)?;
    set(
        &mut order.value,
        "portfolio_allocation_factor",
        json_number(factor)?,
    )?;
    set(
        &mut order.value,
        "portfolio_requested_risk_amount",
        json_number(demand)?,
    )?;
    set(
        &mut order.value,
        "portfolio_allocated_risk_amount",
        json_number(allocated_risk)?,
    )?;
    set(&mut order.value, "capital_at_open", json_number(capital)?)?;
    Ok(())
}

fn reject_order(order: &mut Order, reason: &str) -> Result<(), CombineOverallError> {
    for field in [
        "position_size",
        "risk_amount",
        "remaining_entry_quantity",
        "remaining_position_size",
        "closed_position_size",
        "realized_profit_loss",
        "gross_realized_profit_loss",
    ] {
        set(&mut order.value, field, json!(0.0))?;
    }
    set(&mut order.value, "trade_costs", json!({}))?;
    set(&mut order.value, "entry_fills", json!([]))?;
    set(&mut order.value, "exit_fills", json!([]))?;
    set(&mut order.value, "portfolio_entry_rejected", json!(true))?;
    set(&mut order.value, "entry_status", json!("cancelled"))?;
    set(&mut order.value, "close_date", Value::Null)?;
    set(
        &mut order.value,
        "close_reason",
        Value::String(reason.to_owned()),
    )?;
    set(
        &mut order.value,
        "portfolio_rejection_reason",
        Value::String(reason.to_owned()),
    )?;
    set(&mut order.value, "close_price", Value::Null)?;
    set(&mut order.value, "profit_loss", Value::Null)?;
    order.rejected = true;
    Ok(())
}

fn apply_shared_capital(
    orders: &mut [Order],
    mut events: Vec<Event>,
    initial_capital: f64,
    configuration: &Value,
) -> Result<f64, CombineOverallError> {
    if !initial_capital.is_finite() || initial_capital <= 0.0 {
        return Err(CombineOverallError::InvalidConfiguration);
    }

    // Order same-time exits before entries so released capital is available immediately.
    events.sort_by(|left, right| {
        left.date
            .cmp(&right.date)
            .then_with(|| right.is_exit.cmp(&left.is_exit))
            .then_with(|| left.is_entry_fill.cmp(&right.is_entry_fill))
            .then_with(|| {
                (&left.pair, left.order_id, left.sequence).cmp(&(
                    &right.pair,
                    right.order_id,
                    right.sequence,
                ))
            })
    });
    let per_order_costs = per_order_cost_components(configuration);
    let unfilled_policy = text(
        configuration.get("unfilled_order_policy"),
        "unfilled_order_policy",
        "keep",
        CombineOverallError::InvalidConfiguration,
    )?;
    let mut capital = initial_capital;
    let mut reserved_risk = 0.0;
    let mut reserved_margin = 0.0;
    let mut demands = vec![0.0; orders.len()];
    let mut sizing_factors = vec![1.0; orders.len()];
    let mut margin_demands = vec![0.0; orders.len()];
    let mut offset = 0_usize;

    while offset < events.len() {
        let date = events
            .get(offset)
            .map(|event| event.date.as_str())
            .ok_or(CombineOverallError::InvalidEvaluation)?;
        let mut end = offset;
        while events
            .get(end)
            .is_some_and(|event| event.date.as_str() == date)
        {
            end += 1;
        }
        let same_time_events = events
            .get(offset..end)
            .ok_or(CombineOverallError::InvalidEvaluation)?;

        // Release risk and margin on exits before allocating this timestamp's entries.
        for event in same_time_events {
            if !event.is_exit {
                continue;
            }
            let order = orders
                .get_mut(event.order_index)
                .ok_or(CombineOverallError::InvalidTrade)?;
            if order.rejected {
                continue;
            }
            if event.is_cash_flow {
                let factor = optional_number(
                    &order.value,
                    "portfolio_allocation_factor",
                    1.0,
                    CombineOverallError::InvalidTrade,
                )?;
                capital = finite(capital + event.cash_flow_amount * factor)?;
                continue;
            }

            let old_active_risk = order.active_risk;
            let old_active_margin = order.active_margin;
            let mut release_risk = old_active_risk;
            let mut release_margin = old_active_margin;
            let exit_fills = order
                .value
                .get("exit_fills")
                .and_then(Value::as_array)
                .ok_or(CombineOverallError::InvalidTrade)?;
            if let Some(fill) = exit_fills.get(event.fill_index) {
                let fill_pnl =
                    optional_number(fill, "profit_loss", 0.0, CombineOverallError::InvalidTrade)?;
                let quantity =
                    optional_number(fill, "quantity", 0.0, CombineOverallError::InvalidTrade)?;
                capital = finite(capital + fill_pnl)?;
                let risk_per_unit = order.requested_risk / order.requested_size;
                let margin_per_unit = order.requested_margin / order.requested_size;
                release_risk = old_active_risk.min(risk_per_unit * quantity);
                release_margin = old_active_margin.min(margin_per_unit * quantity);
                let is_last_fill =
                    !order.close_date.is_empty() && event.fill_index + 1 == exit_fills.len();
                if is_last_fill {
                    release_risk = old_active_risk;
                    release_margin = old_active_margin;
                }
                set_fill_capital(order, event.fill_index, capital, is_last_fill)?;
            } else {
                let profit_loss = optional_number(
                    &order.value,
                    "profit_loss",
                    0.0,
                    CombineOverallError::InvalidTrade,
                )?;
                capital = finite(capital + profit_loss)?;
                set_order_capital(order, capital)?;
            }
            order.active_risk = (old_active_risk - release_risk).max(0.0);
            order.active_margin = (old_active_margin - release_margin).max(0.0);
            reserved_risk = (reserved_risk - release_risk).max(0.0);
            reserved_margin = (reserved_margin - release_margin).max(0.0);
        }

        // Collect opening events for this timestamp and calculate their capital-scaled demands.
        let entry_events = (offset..end)
            .filter(|index| {
                events
                    .get(*index)
                    .is_some_and(|event| !event.is_exit && !event.is_entry_fill)
            })
            .collect::<Vec<_>>();
        let mut total_demand = 0.0;
        let mut total_margin_demand = 0.0;
        for event_index in &entry_events {
            let event = events
                .get(*event_index)
                .ok_or(CombineOverallError::InvalidEvaluation)?;
            let order = orders
                .get(event.order_index)
                .ok_or(CombineOverallError::InvalidTrade)?;
            let cancelled_entry = optional_number(
                &order.value,
                "cancelled_entry_quantity",
                0.0,
                CombineOverallError::InvalidTrade,
            )?;
            let risk_basis = if unfilled_policy == "cancel" && cancelled_entry > 0.0 {
                optional_number(
                    &order.value,
                    "risk_amount",
                    0.0,
                    CombineOverallError::InvalidTrade,
                )?
            } else {
                order.requested_risk
            };
            if order.initial_local_capital <= 0.0 {
                return Err(CombineOverallError::InvalidTrade);
            }
            let sizing_factor = capital / order.initial_local_capital;
            let demand = finite(risk_basis * sizing_factor)?;
            let margin_basis_factor = if unfilled_policy == "cancel" && cancelled_entry > 0.0 {
                (optional_number(
                    &order.value,
                    "position_size",
                    0.0,
                    CombineOverallError::InvalidTrade,
                )? / order.requested_size)
                    .min(1.0)
            } else {
                1.0
            };
            let margin_demand =
                finite(order.requested_margin * sizing_factor * margin_basis_factor)?;
            let demand_slot = demands
                .get_mut(event.order_index)
                .ok_or(CombineOverallError::InvalidTrade)?;
            *demand_slot = demand;
            let sizing_slot = sizing_factors
                .get_mut(event.order_index)
                .ok_or(CombineOverallError::InvalidTrade)?;
            *sizing_slot = sizing_factor;
            let margin_slot = margin_demands
                .get_mut(event.order_index)
                .ok_or(CombineOverallError::InvalidTrade)?;
            *margin_slot = margin_demand;
            total_demand = finite(total_demand + demand)?;
            total_margin_demand = finite(total_margin_demand + margin_demand)?;
        }

        // Include entry costs in available capital and margin before sharing the portfolio.
        let available_capital = (capital - reserved_risk).max(0.0);
        let mut fixed_costs = 0.0;
        let mut variable_costs = 0.0;
        for event_index in &entry_events {
            let event = events
                .get(*event_index)
                .ok_or(CombineOverallError::InvalidEvaluation)?;
            let order = orders
                .get(event.order_index)
                .ok_or(CombineOverallError::InvalidTrade)?;
            let fills = order
                .value
                .get("entry_fills")
                .and_then(Value::as_array)
                .ok_or(CombineOverallError::InvalidTrade)?;
            for fill in fills {
                let Some(costs) = fill.get("trade_costs").and_then(Value::as_object) else {
                    continue;
                };
                let factor = sizing_factors
                    .get(event.order_index)
                    .copied()
                    .ok_or(CombineOverallError::InvalidTrade)?;
                for (component, amount) in costs {
                    let amount = number(
                        Some(amount),
                        component,
                        0.0,
                        CombineOverallError::InvalidTrade,
                    )?;
                    if per_order_costs.contains(component) {
                        fixed_costs = finite(fixed_costs + amount)?;
                    } else {
                        variable_costs = finite(variable_costs + amount * factor)?;
                    }
                }
            }
        }
        let available_after_fixed = (available_capital - fixed_costs).max(0.0);
        let allocation_demand = finite(total_demand + variable_costs)?;
        let risk_factor = if allocation_demand > available_after_fixed && allocation_demand > 0.0 {
            available_after_fixed / allocation_demand
        } else {
            1.0
        };
        let available_margin = (capital - reserved_margin - fixed_costs).max(0.0);
        let margin_allocation_demand = finite(total_margin_demand + variable_costs)?;
        let margin_factor =
            if margin_allocation_demand > available_margin && margin_allocation_demand > 0.0 {
                available_margin / margin_allocation_demand
            } else {
                1.0
            };
        let shared_factor = risk_factor.min(margin_factor);

        // Scale all orders at this timestamp and reject entries with zero allocation.
        for event_index in &entry_events {
            let event = events
                .get(*event_index)
                .ok_or(CombineOverallError::InvalidEvaluation)?;
            let order = orders
                .get_mut(event.order_index)
                .ok_or(CombineOverallError::InvalidTrade)?;
            let demand = demands
                .get(event.order_index)
                .copied()
                .ok_or(CombineOverallError::InvalidTrade)?;
            let sizing_factor = sizing_factors
                .get(event.order_index)
                .copied()
                .ok_or(CombineOverallError::InvalidTrade)?;
            let factor = finite(sizing_factor * shared_factor)?;
            let allocated_risk = finite(demand * shared_factor)?;
            if factor == 0.0 && order.requested_risk > 0.0 {
                let reason = if margin_factor == 0.0 {
                    "insufficient_shared_initial_margin"
                } else {
                    "portfolio_capital_unavailable"
                };
                allocate_order(
                    order,
                    factor,
                    demand,
                    allocated_risk,
                    capital,
                    &per_order_costs,
                )?;
                reject_order(order, reason)?;
                set(
                    &mut order.value,
                    "portfolio_allocation_factor",
                    json_number(factor)?,
                )?;
                set(
                    &mut order.value,
                    "portfolio_requested_risk_amount",
                    json_number(demand)?,
                )?;
                set(
                    &mut order.value,
                    "portfolio_allocated_risk_amount",
                    json_number(allocated_risk)?,
                )?;
                continue;
            }
            allocate_order(
                order,
                factor,
                demand,
                allocated_risk,
                capital,
                &per_order_costs,
            )?;
            order.active_risk = allocated_risk;
            order.active_margin = finite(
                margin_demands
                    .get(event.order_index)
                    .copied()
                    .ok_or(CombineOverallError::InvalidTrade)?
                    * shared_factor,
            )?;
            reserved_risk = finite(reserved_risk + order.active_risk)?;
            reserved_margin = finite(reserved_margin + order.active_margin)?;
        }

        // Deduct scaled entry-fill costs after allocation and leave rejected trades untouched.
        for event in same_time_events {
            if event.is_exit || !event.is_entry_fill {
                continue;
            }
            let order = orders
                .get(event.order_index)
                .ok_or(CombineOverallError::InvalidTrade)?;
            if order.rejected {
                continue;
            }
            let fill = order
                .value
                .get("entry_fills")
                .and_then(Value::as_array)
                .and_then(|fills| fills.get(event.fill_index))
                .ok_or(CombineOverallError::InvalidTrade)?;
            capital = finite(capital - sum_costs(fill.get("trade_costs"))?)?;
        }
        offset = end;
    }

    finite(capital)
}

fn copy_configuration_value(
    configuration: &Value,
    result: &mut Map<String, Value>,
    source: &str,
    target: &str,
    fallback: Value,
) {
    result.insert(
        target.to_owned(),
        configuration.get(source).cloned().unwrap_or(fallback),
    );
}

fn copy_configuration_number(
    configuration: &Value,
    result: &mut Map<String, Value>,
    source: &str,
    fallback: f64,
) -> Result<(), CombineOverallError> {
    let value = configuration_number(configuration.get(source), source, fallback)?;
    result.insert(source.to_owned(), json_number(value)?);
    Ok(())
}

fn execution_config(configuration: &Value) -> Result<Value, CombineOverallError> {
    let mut result = Map::new();
    result.insert(
        "slippage_enabled".to_owned(),
        json!(filter_boolean(configuration.get("slippage_enabled"))),
    );
    copy_configuration_value(
        configuration,
        &mut result,
        "slippage_mode",
        "slippage_mode",
        json!("fixed"),
    );
    copy_configuration_value(
        configuration,
        &mut result,
        "slippage_direction",
        "slippage_direction",
        json!("adverse_only"),
    );
    copy_configuration_value(
        configuration,
        &mut result,
        "slippage_unit",
        "slippage_unit",
        json!("pips"),
    );
    let fixed_slippage = configuration_number(
        configuration.get("fixed_slippage"),
        "fixed_slippage",
        configuration_number(configuration.get("slippage_pips"), "slippage_pips", 0.0)?,
    )?;
    result.insert("fixed_slippage".to_owned(), json_number(fixed_slippage)?);
    for (field, fallback) in [
        ("slippage_pips", 0.0),
        ("base_slippage", 0.0),
        ("volatility_factor", 0.0),
        ("volume_impact_factor", 0.0),
        ("spread_factor", 0.0),
        ("maximum_slippage", 10.0),
        ("minimum_slippage", 0.0),
        ("mean", 0.0),
        ("standard_deviation", 1.0),
        ("partial_fill_ratio", 1.0),
        ("max_participation_rate", 0.1),
    ] {
        copy_configuration_number(configuration, &mut result, field, fallback)?;
    }
    if let Some(pip_size) = configuration.get("slippage_pip_size") {
        let value = if pip_size.is_null() {
            Value::Null
        } else {
            json_number(configuration_number(
                Some(pip_size),
                "slippage_pip_size",
                0.0,
            )?)?
        };
        result.insert("slippage_pip_size".to_owned(), value);
    } else {
        result.insert("slippage_pip_size".to_owned(), Value::Null);
    }
    copy_configuration_value(
        configuration,
        &mut result,
        "distribution",
        "distribution",
        json!("uniform"),
    );
    if let Some(seed) = configuration
        .get("random_seed")
        .filter(|seed| !seed.is_null())
    {
        let numeric = configuration_number(Some(seed), "random_seed", 0.0)?;
        let truncated = numeric.trunc();
        let encoded = truncated.to_string();
        let integer = encoded
            .parse::<i64>()
            .map_err(|_| CombineOverallError::InvalidConfiguration)?;
        result.insert("random_seed".to_owned(), json!(integer));
    } else {
        result.insert("random_seed".to_owned(), Value::Null);
    }
    result.insert(
        "partial_fill_enabled".to_owned(),
        json!(filter_boolean(configuration.get("partial_fill_enabled"))),
    );
    copy_configuration_value(
        configuration,
        &mut result,
        "partial_fill_mode",
        "partial_fill_mode",
        json!("fixed"),
    );
    copy_configuration_value(
        configuration,
        &mut result,
        "volume_source",
        "volume_source",
        json!("traded_volume"),
    );
    copy_configuration_value(
        configuration,
        &mut result,
        "execution_volume_period",
        "execution_volume_period",
        json!("candle"),
    );
    copy_configuration_value(
        configuration,
        &mut result,
        "unfilled_order_policy",
        "unfilled_order_policy",
        json!("keep"),
    );
    result.insert(
        "include_cash_flows".to_owned(),
        json!(filter_boolean(configuration.get("include_cash_flows"))),
    );
    result.insert(
        "trade_costs".to_owned(),
        configuration
            .get("trade_costs")
            .cloned()
            .unwrap_or_else(|| json!({})),
    );
    Ok(Value::Object(result))
}

fn build_result(input: BuildResultInput<'_>) -> Result<Value, CombineOverallError> {
    let BuildResultInput {
        pair_runs,
        configuration,
        market_type_name,
        orders,
        initial_capital,
        ending_capital,
        flows,
        include_decisions,
    } = input;
    // Merge pair decisions in chronological order, adding their pair identity.
    let mut decisions = Vec::new();
    let mut evaluated_candle_count = 0_u64;
    for pair_run in pair_runs.iter_mut() {
        let pair = text(
            pair_run.get("pair_name"),
            "pair_name",
            "",
            CombineOverallError::InvalidEvaluation,
        )?;
        let result = pair_run
            .get_mut("result")
            .filter(|result| result.is_object())
            .ok_or(CombineOverallError::InvalidEvaluation)?;
        let pair_candle_count =
            if let Some(count) = result.get("evaluated_candle_count").and_then(Value::as_u64) {
                count
            } else {
                let mut candle_ids = HashSet::new();
                if let Some(pair_decisions) = result.get("results").and_then(Value::as_array) {
                    for decision in pair_decisions {
                        if let Some(candle_id) = decision
                            .get("candle")
                            .and_then(|candle| candle.get("id"))
                            .and_then(Value::as_u64)
                        {
                            candle_ids.insert(candle_id);
                        }
                    }
                }
                u64::try_from(candle_ids.len()).map_err(|_| CombineOverallError::Overflow)?
            };
        evaluated_candle_count = evaluated_candle_count
            .checked_add(pair_candle_count)
            .ok_or(CombineOverallError::Overflow)?;
        if !include_decisions {
            if let Some(pair_decisions) = result.get_mut("results").and_then(Value::as_array_mut) {
                pair_decisions.clear();
            }
            continue;
        }
        let pair_decisions = result
            .get_mut("results")
            .and_then(Value::as_array_mut)
            .ok_or(CombineOverallError::InvalidEvaluation)?;
        for mut decision in pair_decisions.drain(..) {
            set(&mut decision, "pair", Value::String(pair.clone()))?;
            let candle = decision
                .get("candle")
                .filter(|candle| candle.is_object())
                .ok_or(CombineOverallError::InvalidEvaluation)?;
            let _ = text(
                candle.get("price_date"),
                "price_date",
                "",
                CombineOverallError::InvalidEvaluation,
            )?;
            decisions.push(decision);
        }
    }
    decisions.sort_by(|left, right| {
        let left_date = left
            .get("candle")
            .and_then(|candle| candle.get("price_date"))
            .and_then(Value::as_str)
            .unwrap_or_default();
        let right_date = right
            .get("candle")
            .and_then(|candle| candle.get("price_date"))
            .and_then(Value::as_str)
            .unwrap_or_default();
        let left_pair = left.get("pair").and_then(Value::as_str).unwrap_or_default();
        let right_pair = right
            .get("pair")
            .and_then(Value::as_str)
            .unwrap_or_default();
        (left_date, left_pair).cmp(&(right_date, right_pair))
    });

    // Normalize orders before building the shared order history and cash-flow records.
    for order in orders.iter_mut() {
        normalize_order(order)?;
    }
    let mut order_history = orders
        .iter()
        .map(|order| order.value.clone())
        .collect::<Vec<_>>();
    order_history.sort_by(|left, right| {
        let left_close = left
            .get("close_date")
            .and_then(Value::as_str)
            .unwrap_or("9999-12-31 23:59:59");
        let right_close = right
            .get("close_date")
            .and_then(Value::as_str)
            .unwrap_or("9999-12-31 23:59:59");
        let left_pair = left.get("pair").and_then(Value::as_str).unwrap_or_default();
        let right_pair = right
            .get("pair")
            .and_then(Value::as_str)
            .unwrap_or_default();
        let left_id = left.get("id").and_then(Value::as_u64).unwrap_or_default();
        let right_id = right.get("id").and_then(Value::as_u64).unwrap_or_default();
        (left_close, left_pair, left_id).cmp(&(right_close, right_pair, right_id))
    });

    // Scale cash flows by each order's final portfolio allocation.
    let mut combined_cash_flows = Vec::new();
    let mut cash_flow_total = 0.0;
    for flow in flows {
        let order = orders
            .get(flow.order_index)
            .ok_or(CombineOverallError::InvalidTrade)?;
        if flag(
            order.value.get("portfolio_entry_rejected"),
            CombineOverallError::InvalidTrade,
        )? {
            continue;
        }
        let factor = number(
            order.value.get("portfolio_allocation_factor"),
            "portfolio_allocation_factor",
            1.0,
            CombineOverallError::InvalidTrade,
        )?;
        let amount = finite(flow.amount * factor)?;
        cash_flow_total = finite(cash_flow_total + amount)?;
        combined_cash_flows.push(json!({
            "pair": flow.pair,
            "order_id": flow.order_id,
            "recognized_at": flow.date,
            "amount": amount,
        }));
    }

    // Calculate average per-pair capital from the original pair results.
    let mut initial_sum = 0.0;
    let mut ending_sum = 0.0;
    for pair_run in pair_runs.iter() {
        let pair_result = pair_run
            .get("result")
            .filter(|result| result.is_object())
            .ok_or(CombineOverallError::InvalidEvaluation)?;
        let pair_initial = number(
            pair_result.get("initial_capital"),
            "initial_capital",
            configuration_number(configuration.get("initial_capital"), "initial_capital", 0.0)?,
            CombineOverallError::InvalidEvaluation,
        )?;
        let pair_ending = number(
            pair_result.get("ending_capital"),
            "ending_capital",
            number(
                pair_result.get("initial_capital"),
                "initial_capital",
                configuration_number(configuration.get("initial_capital"), "initial_capital", 0.0)?,
                CombineOverallError::InvalidEvaluation,
            )?,
            CombineOverallError::InvalidEvaluation,
        )?;
        initial_sum = finite(initial_sum + pair_initial)?;
        ending_sum = finite(ending_sum + pair_ending)?;
    }
    let pair_count = u64::try_from(pair_runs.len()).map_err(|_| CombineOverallError::Overflow)?;
    let count = pair_count as f64;
    let capital_mode = text(
        configuration.get("capital_mode"),
        "capital_mode",
        "separate",
        CombineOverallError::InvalidConfiguration,
    )?;
    let timeframe = text(
        configuration.get("timeframe_name"),
        "timeframe_name",
        "",
        CombineOverallError::InvalidConfiguration,
    )?;
    let from = text(
        configuration.get("from"),
        "from",
        "",
        CombineOverallError::InvalidConfiguration,
    )?;
    let to = text(
        configuration.get("to"),
        "to",
        "",
        CombineOverallError::InvalidConfiguration,
    )?;
    Ok(json!({
        "pair": format!("Overall · {market_type_name}"),
        "timeframe": timeframe,
        "from": from,
        "to": to,
        "initial_capital": initial_capital,
        "capital_mode": capital_mode,
        "successful_pair_count": pair_count,
        "evaluated_candle_count": evaluated_candle_count,
        "average_initial_capital_per_pair": initial_sum / count,
        "average_ending_capital_per_pair": ending_sum / count,
        "execution_config": execution_config(configuration)?,
        "ending_capital": ending_capital,
        "cash_flows": combined_cash_flows,
        "cash_flow_total": cash_flow_total,
        "results": decisions,
        "order_history": order_history,
    }))
}

fn calculate_metrics(
    result: &Value,
    initial_capital: f64,
) -> Result<PerformanceMetrics, CombineOverallError> {
    let orders = result
        .get("order_history")
        .and_then(Value::as_array)
        .ok_or(CombineOverallError::InvalidEvaluation)?;
    let mut trades = Vec::with_capacity(orders.len());
    let mut movements = Vec::new();
    for (order_index, order) in orders.iter().enumerate() {
        let profit_loss = order
            .get("profit_loss")
            .filter(|profit_loss| !profit_loss.is_null());
        let is_closed = !optional_date(order, "close_date")?.is_empty();
        let rejected = flag(
            order.get("portfolio_entry_rejected"),
            CombineOverallError::InvalidTrade,
        )?;
        trades.push(Trade {
            profit_loss: number(
                profit_loss,
                "profit_loss",
                0.0,
                CombineOverallError::InvalidTrade,
            )?,
            has_profit_loss: profit_loss.is_some(),
            is_closed,
            portfolio_entry_rejected: rejected,
        });
        let exit_fills = order
            .get("exit_fills")
            .and_then(Value::as_array)
            .ok_or(CombineOverallError::InvalidTrade)?;
        if !exit_fills.is_empty() {
            for (fill_index, fill) in exit_fills.iter().enumerate() {
                let date = optional_date(fill, "date")?;
                let capital_after = fill
                    .get("capital_after")
                    .filter(|capital| !capital.is_null());
                if date.is_empty() || capital_after.is_none() {
                    continue;
                }
                movements.push(Movement {
                    timestamp_micros: timestamp_micros(&date)?,
                    order_index: u64::try_from(order_index)
                        .map_err(|_| CombineOverallError::Overflow)?,
                    fill_index: u64::try_from(fill_index)
                        .map_err(|_| CombineOverallError::Overflow)?,
                    capital_after: number(
                        capital_after,
                        "capital_after",
                        0.0,
                        CombineOverallError::InvalidTrade,
                    )?,
                    portfolio_entry_rejected: rejected,
                });
            }
        } else if is_closed
            && let Some(capital_after) = order
                .get("capital_after_close")
                .filter(|capital| !capital.is_null())
        {
            movements.push(Movement {
                timestamp_micros: timestamp_micros(&optional_date(order, "close_date")?)?,
                order_index: u64::try_from(order_index)
                    .map_err(|_| CombineOverallError::Overflow)?,
                fill_index: 0,
                capital_after: number(
                    Some(capital_after),
                    "capital_after_close",
                    0.0,
                    CombineOverallError::InvalidTrade,
                )?,
                portfolio_entry_rejected: rejected,
            });
        }
    }
    let input = PerformanceMetricsInput {
        initial_capital,
        trades,
        movements,
    };
    calculate_performance_metrics(&input).map_err(|error| match error {
        MetricsError::InvalidInput => CombineOverallError::InvalidEvaluation,
        MetricsError::InvalidTrade => CombineOverallError::InvalidTrade,
        MetricsError::Overflow => CombineOverallError::Overflow,
    })
}
