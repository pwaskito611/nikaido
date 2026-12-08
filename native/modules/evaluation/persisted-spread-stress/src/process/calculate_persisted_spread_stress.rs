use serde_json::{Value, json};

#[derive(Debug, PartialEq, Eq)]
pub enum SpreadStressError {
    InvalidInput,
    InvalidResult,
    NoObservedSpread,
    Overflow,
}

#[derive(Clone, Debug)]
struct Event {
    date: String,
    phase: String,
    bid: Option<f64>,
    ask: Option<f64>,
    spread: Option<f64>,
}

#[derive(Default)]
struct Totals {
    observed_trade_count: u64,
    entry_cost: f64,
    exit_cost: f64,
    baseline_pnl: f64,
    scenario_pnl: f64,
    stop_loss_touched_count: u64,
    stop_loss_triggered_count: u64,
    trades: Vec<Value>,
}

#[derive(Default)]
struct Observation {
    has_entry: bool,
    entry: f64,
    active: Vec<f64>,
}

struct ScenarioParameters {
    is_long: bool,
    triggered: bool,
    entry_cost: f64,
    exit_cost: f64,
    closed_size: f64,
    remaining_size: f64,
    multiplier: f64,
}

pub fn calculate_persisted_spread_stress(
    result_json: &str,
    addition_pips: f64,
    synthetic: bool,
) -> Result<Value, SpreadStressError> {
    if result_json.is_empty() || !addition_pips.is_finite() || addition_pips < 0.0 {
        return Err(SpreadStressError::InvalidInput);
    }
    let envelope: Value =
        serde_json::from_str(result_json).map_err(|_| SpreadStressError::InvalidResult)?;
    if !envelope.is_object() {
        return Err(SpreadStressError::InvalidResult);
    }

    let mut totals = Totals::default();
    if let Some(pair_runs) = envelope.get("pair_runs").and_then(Value::as_array) {
        for pair_run in pair_runs {
            let pair = pair_run
                .get("pair_name")
                .and_then(Value::as_str)
                .filter(|pair| !pair.is_empty())
                .ok_or(SpreadStressError::InvalidResult)?;
            let result = pair_run
                .get("result")
                .filter(|result| result.is_object())
                .ok_or(SpreadStressError::InvalidResult)?;
            process_result(result, Some(pair), addition_pips, synthetic, &mut totals)?;
        }
    } else {
        let result = envelope
            .get("result")
            .filter(|result| result.is_object())
            .ok_or(SpreadStressError::InvalidResult)?;
        let pair_scope = match result.get("successful_pair_count") {
            Some(count) if count.as_u64().is_some_and(|count| count > 0) => None,
            Some(_) => return Err(SpreadStressError::InvalidResult),
            None => optional_text(result, "pair")?.filter(|pair| !pair.is_empty()),
        };
        process_result(
            result,
            pair_scope.as_deref(),
            addition_pips,
            synthetic,
            &mut totals,
        )?;
    }

    if totals.observed_trade_count == 0 && !synthetic {
        return Err(SpreadStressError::NoObservedSpread);
    }
    if !totals.entry_cost.is_finite()
        || !totals.exit_cost.is_finite()
        || !totals.baseline_pnl.is_finite()
        || !totals.scenario_pnl.is_finite()
    {
        return Err(SpreadStressError::Overflow);
    }

    Ok(json!({
        "addition_pips": addition_pips,
        "synthetic": synthetic,
        "trades_with_observed_spread": totals.observed_trade_count,
        "additional_entry_cost": totals.entry_cost,
        "additional_exit_cost": totals.exit_cost,
        "baseline_net_profit_loss": totals.baseline_pnl,
        "scenario_net_profit_loss": totals.scenario_pnl,
        "stop_loss_touched_count": totals.stop_loss_touched_count,
        "stop_loss_triggered_by_spread_count": totals.stop_loss_triggered_count,
        "trades": totals.trades,
    }))
}

fn process_result(
    result: &Value,
    pair_scope: Option<&str>,
    addition_pips: f64,
    synthetic: bool,
    totals: &mut Totals,
) -> Result<(), SpreadStressError> {
    let decisions = result
        .get("results")
        .and_then(Value::as_array)
        .ok_or(SpreadStressError::InvalidResult)?;
    let mut events = Vec::with_capacity(decisions.len());
    for decision in decisions {
        match decision.get("pair") {
            Some(Value::String(pair)) if pair_scope.is_some_and(|scope| pair != scope) => {
                continue;
            }
            Some(Value::String(_)) | None | Some(Value::Null) => {}
            _ => return Err(SpreadStressError::InvalidResult),
        }
        events.push(parse_event(decision)?);
    }

    let orders = result
        .get("order_history")
        .and_then(Value::as_array)
        .ok_or(SpreadStressError::InvalidResult)?;
    for order in orders {
        process_order(order, &events, pair_scope, addition_pips, synthetic, totals)?;
    }
    Ok(())
}

fn parse_event(decision: &Value) -> Result<Event, SpreadStressError> {
    let candle = decision
        .get("candle")
        .filter(|value| value.is_object())
        .ok_or(SpreadStressError::InvalidResult)?;
    let date = candle
        .get("price_date")
        .and_then(Value::as_str)
        .ok_or(SpreadStressError::InvalidResult)?
        .to_owned();
    let bid = optional_number(candle.get("bid_open"))?;
    let ask = optional_number(candle.get("ask_open"))?;
    let spread = match (bid, ask) {
        (Some(bid), Some(ask)) if ask >= bid => Some(ask - bid),
        _ => None,
    };
    if spread.is_some_and(|spread| !spread.is_finite()) {
        return Err(SpreadStressError::Overflow);
    }
    Ok(Event {
        date,
        phase: optional_text(candle, "intrabar_phase")?.unwrap_or_default(),
        bid,
        ask,
        spread,
    })
}

fn process_order(
    order: &Value,
    events: &[Event],
    pair_scope: Option<&str>,
    addition_pips: f64,
    synthetic: bool,
    totals: &mut Totals,
) -> Result<(), SpreadStressError> {
    if !order.is_object()
        || order
            .get("portfolio_entry_rejected")
            .and_then(Value::as_bool)
            .unwrap_or(false)
    {
        return Ok(());
    }
    let signal = optional_text(order, "signal")?.unwrap_or_default();
    let is_long = match signal.as_str() {
        "long" => true,
        "short" => false,
        _ => return Ok(()),
    };
    let pair = optional_text(order, "pair")?
        .or_else(|| pair_scope.map(str::to_owned))
        .filter(|pair| !pair.is_empty())
        .ok_or(SpreadStressError::InvalidResult)?;
    if pair_scope.is_some_and(|scope| pair != scope) {
        return Ok(());
    }

    let entry_date = entry_date(order)?;
    let close_date = optional_text(order, "close_date")?.unwrap_or_default();
    let observation = observe_spread(events, order, &entry_date, &close_date, is_long)?;
    let summary_flag = optional_boolean(order, "has_observed_spread")?;
    let summary_available = summary_flag.is_some();
    let summary_entry = optional_number(order.get("entry_spread"))?;
    let summary_minimum = optional_number(order.get("minimum_spread"))?;
    let summary_maximum = optional_number(order.get("maximum_spread"))?;
    let has_observed =
        summary_flag.unwrap_or(observation.has_entry || !observation.active.is_empty());
    if has_observed {
        totals.observed_trade_count += 1;
    } else if !synthetic {
        return Ok(());
    }

    let pip = pip_size(&pair);
    let spread_addition = addition_pips * pip;
    if !spread_addition.is_finite() {
        return Err(SpreadStressError::Overflow);
    }
    let position_size = finite_or(order, "position_size", 0.0)?;
    let closed_size = finite_or(order, "closed_position_size", 0.0)?;
    let remaining_size = finite_or(order, "remaining_position_size", 0.0)?;
    let multiplier = finite_or(order, "pnl_multiplier", 1.0)?;
    let touched = spread_touches_stop_loss(order, is_long, spread_addition)?;
    let triggered = touched
        && optional_text(order, "close_reason")?.as_deref() != Some("stop_loss")
        && spread_addition > 0.0;
    let scenario_exit_size = if triggered {
        closed_size + remaining_size
    } else {
        closed_size
    };
    let entry_cost = spread_addition / 2.0 * position_size * multiplier;
    let exit_cost = spread_addition / 2.0 * scenario_exit_size * multiplier;
    let baseline = optional_number(order.get("realized_profit_loss"))?
        .or(optional_number(order.get("profit_loss"))?);
    let scenario = calculate_scenario(
        order,
        ScenarioParameters {
            is_long,
            triggered,
            entry_cost,
            exit_cost,
            closed_size,
            remaining_size,
            multiplier,
        },
    )?;
    if !entry_cost.is_finite() || !exit_cost.is_finite() {
        return Err(SpreadStressError::Overflow);
    }
    totals.entry_cost += entry_cost;
    totals.exit_cost += exit_cost;
    totals.baseline_pnl += baseline.unwrap_or(0.0);
    totals.scenario_pnl += scenario.unwrap_or(0.0);
    totals.stop_loss_touched_count += u64::from(touched);
    totals.stop_loss_triggered_count += u64::from(triggered);

    let active_min = if summary_available {
        summary_minimum
    } else {
        observation.active.iter().copied().reduce(f64::min)
    };
    let active_max = if summary_available {
        summary_maximum
    } else {
        observation.active.iter().copied().reduce(f64::max)
    };
    let entry_spread = if summary_available {
        summary_entry
    } else if observation.has_entry {
        Some(observation.entry)
    } else {
        None
    };
    let has_entry = entry_spread.is_some() || synthetic;
    let has_active = active_min.is_some() || synthetic;
    let trade_synthetic = synthetic && !has_observed;
    let order_id = order.get("id").and_then(Value::as_u64).unwrap_or(0);
    totals.trades.push(json!({
        "order_id": order_id,
        "pair": pair,
        "entry_spread_pips": if has_entry { Some(entry_spread.unwrap_or(0.0) / pip) } else { None },
        "minimum_spread_pips": if has_active { Some(active_min.unwrap_or(0.0) / pip) } else { None },
        "maximum_spread_pips": if has_active { Some(active_max.unwrap_or(0.0) / pip) } else { None },
        "scenario_minimum_spread_pips": if has_active { Some(active_min.map_or(0.0, |value| (value + spread_addition) / pip)) } else { None },
        "scenario_maximum_spread_pips": if has_active { Some(active_max.map_or(0.0, |value| (value + spread_addition) / pip)) } else { None },
        "additional_entry_cost": entry_cost,
        "additional_exit_cost": exit_cost,
        "stop_loss_touched": touched,
        "stop_loss_triggered_by_spread": triggered,
        "baseline_profit_loss": baseline,
        "scenario_profit_loss": scenario,
        "synthetic": trade_synthetic,
    }));
    Ok(())
}

fn calculate_scenario(
    order: &Value,
    parameters: ScenarioParameters,
) -> Result<Option<f64>, SpreadStressError> {
    let baseline = optional_number(order.get("realized_profit_loss"))?
        .or(optional_number(order.get("profit_loss"))?);
    if let Some(baseline) = baseline {
        let mut scenario = baseline - parameters.entry_cost - parameters.exit_cost;
        if parameters.triggered {
            let close = optional_number(order.get("close_price"))?;
            let entry = finite_or(order, "entry_price", 0.0)?;
            let stop = finite_or(order, "stop_loss", 0.0)?;
            let direction = if parameters.is_long { 1.0 } else { -1.0 };
            let price_change = close.map_or(direction * (stop - entry), |price| {
                direction * (stop - price)
            });
            scenario += price_change
                * if parameters.closed_size > 0.0 {
                    parameters.closed_size
                } else {
                    parameters.remaining_size
                }
                * parameters.multiplier;
        }
        return scenario
            .is_finite()
            .then_some(Some(scenario))
            .ok_or(SpreadStressError::Overflow);
    }
    if parameters.entry_cost > 0.0 || parameters.exit_cost > 0.0 || parameters.triggered {
        let mut scenario = -parameters.entry_cost - parameters.exit_cost;
        if parameters.triggered {
            let entry = finite_or(order, "entry_price", 0.0)?;
            let stop = finite_or(order, "stop_loss", 0.0)?;
            let direction = if parameters.is_long { 1.0 } else { -1.0 };
            scenario +=
                direction * (stop - entry) * parameters.remaining_size * parameters.multiplier;
        }
        return scenario
            .is_finite()
            .then_some(Some(scenario))
            .ok_or(SpreadStressError::Overflow);
    }
    Ok(None)
}

fn observe_spread(
    events: &[Event],
    order: &Value,
    open_date: &str,
    close_date: &str,
    is_long: bool,
) -> Result<Observation, SpreadStressError> {
    let mut observation = Observation::default();
    let entry_phase = phase_from_source(&entry_source(order)?);
    let fills = array_field(order, "entry_fills")?;
    let mut weighted = 0.0;
    let mut quantity = 0.0;
    for fill in fills {
        let date = optional_text(fill, "date")?.unwrap_or_default();
        let phase = phase_from_source(&optional_text(fill, "source")?.unwrap_or_default());
        let fill_quantity = finite_or(fill, "quantity", 0.0)?;
        if !date.is_empty()
            && fill_quantity > 0.0
            && let Some(spread) = observed_spread_at(events, &date, &phase)
        {
            weighted += spread * fill_quantity;
            quantity += fill_quantity;
        }
    }
    if quantity > 0.0 {
        observation.entry = weighted / quantity;
        observation.has_entry = observation.entry.is_finite();
        if !observation.has_entry {
            return Err(SpreadStressError::Overflow);
        }
    } else {
        let source = entry_source(order)?;
        let phase = phase_from_source(&source);
        if let Some(spread) = observed_spread_at(events, open_date, &phase) {
            observation.entry = spread;
            observation.has_entry = true;
        }
    }

    if events.is_empty() || open_date.is_empty() {
        return Ok(observation);
    }
    let start = events.iter().position(|event| {
        event.date.as_str() > open_date
            || (event.date == open_date && (entry_phase.is_empty() || event.phase == entry_phase))
    });
    let Some(start) = start else {
        return Ok(observation);
    };
    let close_reason = optional_text(order, "close_reason")?.unwrap_or_default();
    let stop = finite_or(order, "stop_loss", 0.0)?;
    let take = finite_or(order, "take_profit", 0.0)?;
    let end_date = if close_date.is_empty() {
        events
            .last()
            .map(|event| event.date.as_str())
            .unwrap_or_default()
    } else {
        close_date
    };
    let exits = array_field(order, "exit_fills")?;
    let exit_phase = exits
        .last()
        .filter(|_| !close_date.is_empty())
        .map(|fill| optional_text(fill, "source"))
        .transpose()?
        .flatten()
        .map_or_else(String::new, |source| phase_from_source(&source));
    let mut end = start;
    for (index, event) in events.iter().enumerate().skip(start) {
        if event.date.as_str() < open_date || event.date.as_str() > end_date {
            continue;
        }
        if event.date == end_date
            && close_reason == "stop_loss"
            && stop_loss_reached(event, is_long, stop)
        {
            end = index;
            break;
        }
        if event.date == end_date
            && close_reason == "take_profit"
            && take_profit_reached(event, is_long, take)
        {
            end = index;
            break;
        }
        if event.date == end_date && !exit_phase.is_empty() {
            if event.phase == exit_phase {
                end = index;
                break;
            }
            continue;
        }
        end = index;
    }
    for event in events.iter().take(end + 1).skip(start) {
        if let Some(spread) = event.spread {
            observation.active.push(spread);
        }
    }
    Ok(observation)
}

fn observed_spread_at(events: &[Event], date: &str, phase: &str) -> Option<f64> {
    events.iter().find_map(|event| {
        (event.date == date && (phase.is_empty() || event.phase == phase))
            .then_some(event.spread)
            .flatten()
    })
}

fn stop_loss_reached(event: &Event, is_long: bool, stop: f64) -> bool {
    match if is_long { event.bid } else { event.ask } {
        Some(quote) => {
            if is_long {
                quote <= stop
            } else {
                quote >= stop
            }
        }
        None => false,
    }
}

fn take_profit_reached(event: &Event, is_long: bool, take: f64) -> bool {
    match if is_long { event.bid } else { event.ask } {
        Some(quote) => {
            if is_long {
                quote >= take
            } else {
                quote <= take
            }
        }
        None => false,
    }
}

fn spread_touches_stop_loss(
    order: &Value,
    is_long: bool,
    addition: f64,
) -> Result<bool, SpreadStressError> {
    let extreme = order
        .get("adverse_extreme")
        .and_then(|value| value.get("price"));
    let Some(extreme) = optional_number(extreme)? else {
        return Ok(false);
    };
    let stop = finite_or(order, "stop_loss", 0.0)?;
    let half = addition / 2.0;
    Ok(if is_long {
        extreme - half <= stop
    } else {
        extreme + half >= stop
    })
}

fn entry_date(order: &Value) -> Result<String, SpreadStressError> {
    let fills = array_field(order, "entry_fills")?;
    for fill in fills {
        if let Some(date) = optional_text(fill, "date")?
            && !date.is_empty()
        {
            return Ok(date);
        }
    }
    Ok(optional_text(order, "open_date")?.unwrap_or_default())
}

fn entry_source(order: &Value) -> Result<String, SpreadStressError> {
    let fills = array_field(order, "entry_fills")?;
    for fill in fills {
        if let Some(source) = optional_text(fill, "source")?
            && !source.is_empty()
        {
            return Ok(source);
        }
    }
    Ok(optional_text(order, "entry_price_source")?.unwrap_or_default())
}

fn array_field<'a>(value: &'a Value, key: &str) -> Result<&'a [Value], SpreadStressError> {
    match value.get(key) {
        None | Some(Value::Null) => Ok(&[]),
        Some(Value::Array(values)) => Ok(values),
        _ => Err(SpreadStressError::InvalidResult),
    }
}

fn optional_number(value: Option<&Value>) -> Result<Option<f64>, SpreadStressError> {
    match value {
        None | Some(Value::Null) => Ok(None),
        Some(value) => value
            .as_f64()
            .filter(|number| number.is_finite())
            .map(Some)
            .ok_or(SpreadStressError::InvalidResult),
    }
}

fn finite_or(value: &Value, key: &str, fallback: f64) -> Result<f64, SpreadStressError> {
    match value.get(key) {
        None | Some(Value::Null) => Ok(fallback),
        Some(value) => value
            .as_f64()
            .filter(|number| number.is_finite())
            .ok_or(SpreadStressError::InvalidResult),
    }
}

fn optional_text(value: &Value, key: &str) -> Result<Option<String>, SpreadStressError> {
    match value.get(key) {
        None | Some(Value::Null) => Ok(None),
        Some(Value::String(text)) => Ok(Some(text.clone())),
        _ => Err(SpreadStressError::InvalidResult),
    }
}

fn optional_boolean(value: &Value, key: &str) -> Result<Option<bool>, SpreadStressError> {
    match value.get(key) {
        None | Some(Value::Null) => Ok(None),
        Some(Value::Bool(value)) => Ok(Some(*value)),
        _ => Err(SpreadStressError::InvalidResult),
    }
}

fn phase_from_source(source: &str) -> String {
    const PHASES: [&str; 7] = [
        "mid_low", "midpoint", "mid_high", "open", "low", "high", "close",
    ];
    PHASES
        .into_iter()
        .find(|phase| {
            source == *phase
                || source
                    .strip_suffix(phase)
                    .is_some_and(|prefix| prefix.ends_with('_'))
        })
        .unwrap_or_default()
        .to_owned()
}

fn pip_size(pair: &str) -> f64 {
    let Some((base, quote)) = pair.split_once('/') else {
        return 0.0001;
    };
    if base.is_empty() || quote.is_empty() || quote.contains('/') {
        return 0.0001;
    }
    if quote.eq_ignore_ascii_case("JPY") {
        0.01
    } else {
        0.0001
    }
}
