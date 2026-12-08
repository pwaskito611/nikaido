use std::collections::{BTreeMap, BTreeSet};

use serde_json::{Map, Value, json};

#[derive(Debug, PartialEq, Eq)]
pub enum PageError {
    InvalidOptions,
    InvalidJson,
    InvalidEvaluation,
    Serialization,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct PageOptions {
    pub page: u32,
    pub page_size: u32,
    pub cluster_count: u32,
    pub selected_cluster: u32,
}

#[derive(Clone, Debug)]
struct Movement {
    date: String,
    order_index: usize,
    fill_index: usize,
    capital: f64,
}

#[derive(Default)]
struct RejectionCounts {
    shared: usize,
    engine: usize,
}

#[derive(Default)]
struct OrderSelection {
    accepted: Vec<Value>,
    rejected: Vec<Value>,
    selected: Vec<Value>,
    displayed: Vec<Value>,
    selected_order_indices: Vec<usize>,
    closed_count: usize,
    total_cost: f64,
    cost_totals: BTreeMap<String, f64>,
}

#[derive(Default)]
struct ClusterData {
    decisions: Vec<Value>,
    movements: Vec<Movement>,
    capital_series: Vec<f64>,
    capital_start: f64,
    capital_end: f64,
    capital_minimum: f64,
    capital_maximum: f64,
    chart_points: String,
}

#[derive(Default)]
struct OrderSummary {
    order_count: usize,
    closed_count: usize,
    wins: usize,
    losses: usize,
    net_profit_loss: f64,
}

pub fn build_session_evaluation_page(
    result_json: &str,
    options: PageOptions,
) -> Result<String, PageError> {
    validate_options(options)?;
    let result: Value = serde_json::from_str(result_json).map_err(|_| PageError::InvalidJson)?;
    let is_evaluation_envelope = result.get("pair_runs").is_some()
        || (result.get("result").is_some() && result.get("performance_metrics").is_some());
    let evaluation = if is_evaluation_envelope {
        result
    } else {
        json!({ "pair_runs": [{ "result": result }] })
    };
    let response = build_page_value(evaluation, options)?;
    serde_json::to_string(&response).map_err(|_| PageError::Serialization)
}

fn build_page_value(mut evaluation: Value, options: PageOptions) -> Result<Value, PageError> {
    let (mut result, performance_metrics, successful_pair_count) =
        normalize_pair_evaluation(&mut evaluation)?;
    let orders = required_array(&result, "order_history")?;
    let decisions = required_array(&result, "results")?;
    validate_finite_values(&result)?;

    let cash_flow_count = result
        .get("cash_flows")
        .and_then(Value::as_array)
        .map_or(0, Vec::len);
    let initial_capital = number(result.get("initial_capital"), 0.0)?;
    let all_movements = movements(orders)?;
    let mut cluster = select_decisions(decisions, options)?;
    let (first_date, last_date) = match cluster.decisions.first().zip(cluster.decisions.last()) {
        Some((first, last)) => (decision_date(first)?, decision_date(last)?),
        None => (String::new(), String::new()),
    };
    let selection = select_orders(orders, options.cluster_count, &first_date, &last_date)?;

    let mut rejection_counts = RejectionCounts::default();
    let mut candles = BTreeSet::new();
    let rejected_page = build_rejection_page(
        &selection.rejected,
        decisions,
        &result,
        &mut rejection_counts,
        &mut candles,
        options,
    )?;
    let evaluated_candle_count = match result.get("evaluated_candle_count").and_then(Value::as_u64)
    {
        Some(count) => count,
        None => u64::try_from(candles.len()).map_err(|_| PageError::InvalidEvaluation)?,
    };
    build_cluster_capital(
        &all_movements,
        &selection.selected_order_indices,
        initial_capital,
        &first_date,
        options.cluster_count,
        &mut cluster,
    )?;

    let summary = summarize_orders(&selection.selected)?;
    let order_page = page_values(&selection.displayed, options, true)?;
    let decision_page = page_values(&cluster.decisions, options, false)?;
    let cost_totals = build_cost_totals(&selection.cost_totals);

    if let Some(fields) = result.as_object_mut() {
        fields.remove("order_history");
        fields.remove("results");
        fields.remove("cash_flows");
    } else {
        return Err(PageError::InvalidEvaluation);
    }

    Ok(json!({
        "result": result,
        "performance_metrics": performance_metrics,
        "successful_pair_count": successful_pair_count,
        "orders": order_page,
        "decisions": decision_page,
        "rejected_orders": rejected_page,
        "order_count": selection.displayed.len(),
        "opened_order_count": selection.accepted.len(),
        "closed_order_count": selection.closed_count,
        "engine_rejected_order_count": rejection_counts.engine,
        "shared_rejected_order_count": rejection_counts.shared,
        "evaluated_candle_count": evaluated_candle_count,
        "cash_flow_count": cash_flow_count,
        "trade_cost_totals": cost_totals,
        "total_additional_trade_costs": selection.total_cost,
        "cluster_count": optional_cluster_value(options.cluster_count),
        "selected_cluster": optional_cluster_value(options.cluster_count)
            .map(|_| Value::from(options.selected_cluster)),
        "cluster_analysis": build_cluster_summary(
            &summary,
            cluster.capital_start,
            cluster.capital_end,
        ),
        "capital_chart": build_capital_chart(&cluster),
    }))
}

fn normalize_pair_evaluation(
    evaluation: &mut Value,
) -> Result<(Value, Value, Option<Value>), PageError> {
    if let Some(result) = evaluation.get("result") {
        let metrics = evaluation
            .get("performance_metrics")
            .cloned()
            .ok_or(PageError::InvalidEvaluation)?;
        return Ok((
            result.clone(),
            metrics,
            evaluation.get("successful_pair_count").cloned(),
        ));
    }

    let pair_runs = required_array(evaluation, "pair_runs")?;
    if pair_runs.len() != 1 {
        return Err(PageError::InvalidEvaluation);
    }
    let pair_run = pair_runs.first().ok_or(PageError::InvalidEvaluation)?;
    let mut result = pair_run
        .get("result")
        .filter(|value| value.is_object())
        .cloned()
        .ok_or(PageError::InvalidEvaluation)?;
    let metrics = calculate_performance_metrics(&result)?;

    if result.get("pair").is_none() {
        if let Some(pair_name) = pair_run.get("pair_name") {
            if let Some(fields) = result.as_object_mut() {
                fields.insert("pair".to_string(), pair_name.clone());
            }
        }
    }

    Ok((result, metrics, Some(Value::from(1))))
}

fn calculate_performance_metrics(result: &Value) -> Result<Value, PageError> {
    let initial_capital = number(result.get("initial_capital"), f64::NAN)?;
    if !initial_capital.is_finite() || initial_capital <= 0.0 {
        return Err(PageError::InvalidEvaluation);
    }
    let orders = required_array(result, "order_history")?;
    let mut closed_trade_count = 0_usize;
    let mut gross_profit = 0.0;
    let mut gross_loss = 0.0;
    let mut capital_movements = Vec::new();

    for (order_index, order) in orders.iter().enumerate() {
        if !is_rejected(order) && is_closed(order) {
            if let Some(profit_loss) = order.get("profit_loss") {
                if let Some(profit_loss) = profit_loss.as_f64() {
                    closed_trade_count += 1;
                    if profit_loss > 0.0 {
                        gross_profit += profit_loss;
                    } else if profit_loss < 0.0 {
                        gross_loss -= profit_loss;
                    }
                }
            }
        }
        append_metric_movements(order, order_index, &mut capital_movements)?;
    }

    capital_movements.sort_by(|left, right| {
        (&left.date, left.order_index, left.fill_index).cmp(&(
            &right.date,
            right.order_index,
            right.fill_index,
        ))
    });

    let has_profit_factor = closed_trade_count != 0 && (gross_profit > 0.0 || gross_loss > 0.0);
    let profit_factor = if !has_profit_factor || gross_loss == 0.0 {
        Value::Null
    } else {
        Value::from(gross_profit / gross_loss)
    };
    let mut peak_capital = initial_capital;
    let mut drawdowns = Vec::new();
    for movement in capital_movements {
        if movement.capital >= peak_capital {
            peak_capital = movement.capital;
        } else if peak_capital > 0.0 {
            drawdowns.push((peak_capital - movement.capital) / peak_capital * 100.0);
        }
    }
    if drawdowns.iter().any(|value: &f64| !value.is_finite()) {
        return Err(PageError::InvalidEvaluation);
    }
    let average_drawdown = if drawdowns.is_empty() {
        0.0
    } else {
        drawdowns.iter().sum::<f64>() / drawdowns.len() as f64
    };
    drawdowns.sort_by(f64::total_cmp);
    let median_drawdown = if drawdowns.is_empty() {
        0.0
    } else {
        median(&drawdowns).ok_or(PageError::InvalidEvaluation)?
    };
    let maximum_drawdown = drawdowns.iter().copied().reduce(f64::max).unwrap_or(0.0);

    Ok(json!({
        "hasProfitFactor": has_profit_factor,
        "profitFactor": profit_factor,
        "closedTradeCount": closed_trade_count,
        "averageDrawdownPercent": average_drawdown,
        "maximumDrawdownPercent": maximum_drawdown,
        "medianDrawdownPercent": median_drawdown,
    }))
}

fn append_metric_movements(
    order: &Value,
    order_index: usize,
    movements: &mut Vec<Movement>,
) -> Result<(), PageError> {
    let closed = is_closed(order);
    let rejected = is_rejected(order);
    if rejected {
        return Ok(());
    }
    if let Some(fills_value) = order.get("exit_fills") {
        let fills = fills_value.as_array().ok_or(PageError::InvalidEvaluation)?;
        if !fills.is_empty() {
            for (fill_index, fill) in fills.iter().enumerate() {
                if let Some(capital) = fill.get("capital_after").and_then(Value::as_f64) {
                    let date = text(fill.get("date"), "")?;
                    movements.push(Movement {
                        date,
                        order_index,
                        fill_index,
                        capital,
                    });
                }
            }
            return Ok(());
        }
    }
    if closed {
        if let Some(capital) = order.get("capital_after_close").and_then(Value::as_f64) {
            let date = text(order.get("close_date"), "")?;
            movements.push(Movement {
                date,
                order_index,
                fill_index: 0,
                capital,
            });
        }
    }
    Ok(())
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

fn validate_options(options: PageOptions) -> Result<(), PageError> {
    if options.page == 0
        || options.page_size == 0
        || options.page_size > 50
        || options.cluster_count > 10
        || (options.cluster_count != 0
            && (options.selected_cluster == 0 || options.selected_cluster > options.cluster_count))
    {
        return Err(PageError::InvalidOptions);
    }
    Ok(())
}

fn required_array<'a>(value: &'a Value, field: &str) -> Result<&'a Vec<Value>, PageError> {
    value
        .get(field)
        .and_then(Value::as_array)
        .ok_or(PageError::InvalidEvaluation)
}

fn number(value: Option<&Value>, fallback: f64) -> Result<f64, PageError> {
    let Some(value) = value else {
        return Ok(fallback);
    };
    if value.is_null() {
        return Ok(fallback);
    }
    let number = value.as_f64().ok_or(PageError::InvalidEvaluation)?;
    if !number.is_finite() {
        return Err(PageError::InvalidEvaluation);
    }
    Ok(number)
}

fn text(value: Option<&Value>, fallback: &str) -> Result<String, PageError> {
    match value {
        None | Some(Value::Null) => Ok(fallback.to_string()),
        Some(Value::String(value)) => Ok(value.clone()),
        _ => Err(PageError::InvalidEvaluation),
    }
}

fn flag(value: Option<&Value>) -> bool {
    value.and_then(Value::as_bool).unwrap_or(false)
}

fn is_rejected(order: &Value) -> bool {
    flag(order.get("portfolio_entry_rejected"))
}

fn is_closed(order: &Value) -> bool {
    order
        .get("close_date")
        .is_some_and(|value| !value.is_null())
}

fn decision_date(decision: &Value) -> Result<String, PageError> {
    let date = decision
        .get("candle")
        .and_then(|candle| candle.get("price_date"));
    text(date, "")
}

fn movements(orders: &[Value]) -> Result<Vec<Movement>, PageError> {
    let mut result = Vec::new();
    for (order_index, order) in orders.iter().enumerate() {
        if is_rejected(order) {
            continue;
        }
        if let Some(fills_value) = order.get("exit_fills") {
            let fills = fills_value.as_array().ok_or(PageError::InvalidEvaluation)?;
            if !fills.is_empty() {
                for (fill_index, fill) in fills.iter().enumerate() {
                    if fill
                        .get("capital_after")
                        .is_some_and(|value| !value.is_null())
                    {
                        result.push(Movement {
                            date: text(fill.get("date"), "")?,
                            order_index,
                            fill_index,
                            capital: number(fill.get("capital_after"), 0.0)?,
                        });
                    }
                }
                continue;
            }
        }
        append_close_movement(order, order_index, &mut result)?;
    }
    result.sort_by(|left, right| {
        (&left.date, left.order_index, left.fill_index).cmp(&(
            &right.date,
            right.order_index,
            right.fill_index,
        ))
    });
    Ok(result)
}

fn append_close_movement(
    order: &Value,
    order_index: usize,
    result: &mut Vec<Movement>,
) -> Result<(), PageError> {
    if order.get("close_date").is_none_or(Value::is_null)
        || order.get("capital_after_close").is_none_or(Value::is_null)
    {
        return Ok(());
    }
    result.push(Movement {
        date: text(order.get("close_date"), "")?,
        order_index,
        fill_index: 0,
        capital: number(order.get("capital_after_close"), 0.0)?,
    });
    Ok(())
}

fn select_decisions(decisions: &[Value], options: PageOptions) -> Result<ClusterData, PageError> {
    let decisions: Vec<&Value> = decisions
        .iter()
        .filter(|decision| decision.get("signal").and_then(Value::as_str) != Some("none"))
        .collect();
    if options.cluster_count == 0 {
        return Ok(ClusterData {
            decisions: decisions.into_iter().cloned().collect(),
            ..ClusterData::default()
        });
    }
    let count = usize::try_from(options.cluster_count).map_err(|_| PageError::InvalidOptions)?;
    let selected =
        usize::try_from(options.selected_cluster - 1).map_err(|_| PageError::InvalidOptions)?;
    let start = selected
        .checked_mul(decisions.len())
        .ok_or(PageError::InvalidOptions)?
        / count;
    let end = (selected + 1)
        .checked_mul(decisions.len())
        .ok_or(PageError::InvalidOptions)?
        / count;
    Ok(ClusterData {
        decisions: decisions
            .get(start..end)
            .ok_or(PageError::InvalidEvaluation)?
            .iter()
            .map(|decision| (*decision).clone())
            .collect(),
        ..ClusterData::default()
    })
}

fn select_orders(
    orders: &[Value],
    cluster_count: u32,
    first_date: &str,
    last_date: &str,
) -> Result<OrderSelection, PageError> {
    let mut selection = OrderSelection::default();
    for (order_index, order) in orders.iter().enumerate() {
        if is_rejected(order) {
            selection.rejected.push(order.clone());
        } else {
            selection.accepted.push(order.clone());
        }
        if is_closed(order) {
            selection.closed_count += 1;
        }
        if let Some(costs) = order.get("trade_costs").and_then(Value::as_object) {
            for (name, value) in costs {
                let amount = number(Some(value), 0.0)?;
                *selection.cost_totals.entry(name.clone()).or_default() += amount;
                selection.total_cost += amount;
            }
        }

        let included = if cluster_count == 0 {
            true
        } else if first_date.is_empty() {
            false
        } else {
            let open_date = text(order.get("open_date"), "")?;
            let mut in_range = open_date.as_str() >= first_date && open_date.as_str() <= last_date;
            if let Some(fills) = order.get("exit_fills") {
                let fills = fills.as_array().ok_or(PageError::InvalidEvaluation)?;
                for fill in fills {
                    let date = text(fill.get("date"), "")?;
                    in_range |= !date.is_empty()
                        && date.as_str() >= first_date
                        && date.as_str() <= last_date;
                }
            }
            in_range
        };
        if included {
            selection.selected.push(order.clone());
            selection.selected_order_indices.push(order_index);
        }
    }
    selection.displayed = selection
        .selected
        .iter()
        .filter(|order| !is_rejected(order))
        .cloned()
        .collect();
    Ok(selection)
}

fn build_rejection_page(
    rejected_orders: &[Value],
    decisions: &[Value],
    result: &Value,
    counts: &mut RejectionCounts,
    candles: &mut BTreeSet<String>,
    options: PageOptions,
) -> Result<Value, PageError> {
    let mut details = Vec::new();
    for order in rejected_orders {
        counts.shared += 1;
        details.push(json!({
            "pair": order_pair(order, result)?,
            "order_id": order.get("id").cloned().unwrap_or(Value::Null),
            "date": text(order.get("open_date"), "")?,
            "signal": text(order.get("signal"), "unknown")?,
            "quantity": order.get("requested_position_size").cloned().unwrap_or(Value::Null),
            "quantity_unit": text(order.get("quantity_unit"), "units")?,
            "reason": text(
                order.get("portfolio_rejection_reason"),
                &text(order.get("close_reason"), "shared_capital_rejected")?,
            )?,
            "source": "shared_portfolio",
        }));
    }
    for (index, decision) in decisions.iter().enumerate() {
        let date = decision_date(decision)?;
        let pair = text(decision.get("pair"), &text(result.get("pair"), "")?)?;
        let key = if date.is_empty() {
            format!("{pair}\0decision-{index}")
        } else {
            format!("{pair}\0{date}")
        };
        candles.insert(key);
        if text(decision.get("entry_order_status"), "")? != "rejected" {
            continue;
        }
        counts.engine += 1;
        details.push(json!({
            "pair": pair,
            "order_id": Value::Null,
            "date": date,
            "signal": text(decision.get("signal"), "unknown")?,
            "quantity": decision.get("quantity").cloned().unwrap_or(Value::Null),
            "quantity_unit": text(decision.get("quantity_unit"), "units")?,
            "reason": text(decision.get("entry_rejection_reason"), "engine_rejected")?,
            "source": "engine",
        }));
    }
    details.sort_by(|left, right| {
        (
            left.get("date").and_then(Value::as_str).unwrap_or_default(),
            left.get("pair").and_then(Value::as_str).unwrap_or_default(),
            left.get("source")
                .and_then(Value::as_str)
                .unwrap_or_default(),
        )
            .cmp(&(
                right
                    .get("date")
                    .and_then(Value::as_str)
                    .unwrap_or_default(),
                right
                    .get("pair")
                    .and_then(Value::as_str)
                    .unwrap_or_default(),
                right
                    .get("source")
                    .and_then(Value::as_str)
                    .unwrap_or_default(),
            ))
    });
    page_values(&details, options, false)
}

fn order_pair(order: &Value, result: &Value) -> Result<String, PageError> {
    text(order.get("pair"), &text(result.get("pair"), "")?)
}

fn build_cluster_capital(
    all_movements: &[Movement],
    selected_order_indices: &[usize],
    initial_capital: f64,
    first_date: &str,
    cluster_count: u32,
    cluster: &mut ClusterData,
) -> Result<(), PageError> {
    cluster.capital_start = initial_capital;
    if cluster_count != 0 && !first_date.is_empty() {
        for movement in all_movements {
            if movement.date.as_str() < first_date {
                cluster.capital_start = movement.capital;
            }
        }
    }
    cluster.movements = all_movements
        .iter()
        .filter(|movement| {
            cluster_count == 0 || selected_order_indices.contains(&movement.order_index)
        })
        .cloned()
        .collect();
    cluster.capital_series.push(cluster.capital_start);
    cluster
        .capital_series
        .extend(cluster.movements.iter().map(|movement| movement.capital));
    cluster.capital_end = cluster
        .capital_series
        .last()
        .copied()
        .unwrap_or(cluster.capital_start);
    cluster.capital_minimum = cluster
        .capital_series
        .iter()
        .copied()
        .reduce(f64::min)
        .unwrap_or(cluster.capital_start);
    cluster.capital_maximum = cluster
        .capital_series
        .iter()
        .copied()
        .reduce(f64::max)
        .unwrap_or(cluster.capital_start);
    cluster.chart_points = build_chart_points(
        &cluster.capital_series,
        cluster.capital_minimum,
        cluster.capital_maximum,
    )?;
    Ok(())
}

fn build_chart_points(series: &[f64], minimum: f64, maximum: f64) -> Result<String, PageError> {
    let range = (maximum - minimum).max(1.0);
    let points_count = series.len().min(50);
    let mut points = Vec::new();
    for point in 0..points_count {
        let index = if points_count == 1 {
            0
        } else {
            point * (series.len() - 1) / (points_count - 1)
        };
        let x = if series.len() == 1 {
            24.0
        } else {
            24.0 + 592.0 * index as f64 / (series.len() - 1) as f64
        };
        let capital = series.get(index).ok_or(PageError::InvalidEvaluation)?;
        let y = 12.0 + 150.0 * (maximum - capital) / range;
        points.push(format!("{x:.2},{y:.2}"));
    }
    if let Some(capital) = series.first().filter(|_| series.len() == 1) {
        points.push(format!(
            "616.00,{:.2}",
            162.0 - 150.0 * (capital - minimum) / range
        ));
    }
    Ok(points.join(" "))
}

fn summarize_orders(orders: &[Value]) -> Result<OrderSummary, PageError> {
    let mut summary = OrderSummary::default();
    for order in orders {
        if is_rejected(order) {
            continue;
        }
        summary.order_count += 1;
        if is_closed(order) {
            summary.closed_count += 1;
            let profit_loss = number(order.get("profit_loss"), 0.0)?;
            if profit_loss > 0.0 {
                summary.wins += 1;
            } else if profit_loss < 0.0 {
                summary.losses += 1;
            }
        }
        summary.net_profit_loss += number(
            order.get("realized_profit_loss"),
            number(order.get("profit_loss"), 0.0)?,
        )?;
    }
    Ok(summary)
}

fn build_cost_totals(cost_totals: &BTreeMap<String, f64>) -> Value {
    let mut totals = Map::new();
    for (name, amount) in cost_totals {
        totals.insert(name.clone(), Value::from(*amount));
    }
    Value::Object(totals)
}

fn build_cluster_summary(summary: &OrderSummary, capital_start: f64, capital_end: f64) -> Value {
    let win_rate = if summary.closed_count == 0 {
        0.0
    } else {
        summary.wins as f64 * 100.0 / summary.closed_count as f64
    };
    json!({
        "orders": summary.order_count,
        "closed": summary.closed_count,
        "wins": summary.wins,
        "losses": summary.losses,
        "win_rate": win_rate,
        "net_profit_loss": summary.net_profit_loss,
        "capital_start": capital_start,
        "capital_end": capital_end,
    })
}

fn build_capital_chart(cluster: &ClusterData) -> Value {
    json!({
        "points": cluster.chart_points,
        "minimum": cluster.capital_minimum,
        "maximum": cluster.capital_maximum,
        "start": cluster.capital_start,
        "end": cluster.capital_end,
    })
}

fn page_values(
    values: &[Value],
    options: PageOptions,
    compact_orders: bool,
) -> Result<Value, PageError> {
    let page = usize::try_from(options.page).map_err(|_| PageError::InvalidOptions)?;
    let page_size = usize::try_from(options.page_size).map_err(|_| PageError::InvalidOptions)?;
    let start = (page - 1)
        .checked_mul(page_size)
        .ok_or(PageError::InvalidOptions)?;
    let mut data = Vec::new();
    if start < values.len() {
        let end = values.len().min(start.saturating_add(page_size));
        for value in values.get(start..end).ok_or(PageError::InvalidEvaluation)? {
            data.push(if compact_orders {
                compact_order(value)
            } else {
                value.clone()
            });
        }
    }
    let last_page = values.len().div_ceil(page_size).max(1);
    Ok(json!({
        "data": data,
        "total": values.len(),
        "current_page": options.page,
        "per_page": options.page_size,
        "last_page": last_page,
    }))
}

fn compact_order(order: &Value) -> Value {
    const FIELDS: [&str; 27] = [
        "pair",
        "id",
        "signal",
        "open_date",
        "close_date",
        "entry_price",
        "entry_price_source",
        "stop_loss",
        "closest_to_stop_loss",
        "take_profit",
        "closest_to_take_profit",
        "risk_amount",
        "capital_at_open",
        "requested_risk_amount",
        "position_size",
        "requested_position_size",
        "strategy_quantity",
        "quantity_unit",
        "quantity_multiplier",
        "remaining_position_size",
        "remaining_entry_quantity",
        "profit_loss",
        "realized_profit_loss",
        "capital_after_close",
        "close_price",
        "close_reason",
        "portfolio_entry_rejected",
    ];
    let mut compact = Map::new();
    for field in FIELDS {
        if let Some(value) = order.get(field) {
            compact.insert(field.to_string(), value.clone());
        }
    }
    let mut exit_fills = Vec::new();
    if let Some(last_fill) = order
        .get("exit_fills")
        .and_then(Value::as_array)
        .and_then(|fills| fills.last())
    {
        let mut fill = Map::new();
        for field in ["date", "capital_after"] {
            if let Some(value) = last_fill.get(field) {
                fill.insert(field.to_string(), value.clone());
            }
        }
        exit_fills.push(Value::Object(fill));
    }
    compact.insert("exit_fills".to_string(), Value::Array(exit_fills));
    Value::Object(compact)
}

fn optional_cluster_value(cluster_count: u32) -> Option<Value> {
    (cluster_count != 0).then(|| Value::from(cluster_count))
}

fn validate_finite_values(value: &Value) -> Result<(), PageError> {
    match value {
        Value::Number(number) => {
            if number.as_f64().is_some_and(|number| !number.is_finite()) {
                return Err(PageError::InvalidEvaluation);
            }
        }
        Value::Array(values) => {
            for value in values {
                validate_finite_values(value)?;
            }
        }
        Value::Object(fields) => {
            for value in fields.values() {
                validate_finite_values(value)?;
            }
        }
        Value::Null | Value::Bool(_) | Value::String(_) => {}
    }
    Ok(())
}
