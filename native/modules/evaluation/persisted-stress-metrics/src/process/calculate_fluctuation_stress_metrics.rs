use serde::Serialize;
use serde_json::Value;

const METRIC_COUNT: usize = 25;

#[derive(Debug, PartialEq, Eq)]
pub enum StressMetricsError {
    InvalidInput,
    InvalidValue(String),
    Overflow,
}

#[derive(Debug, Serialize)]
pub struct StressMetrics {
    #[serde(rename = "hasProfitFactor")]
    pub has_profit_factor: bool,
    pub values: [f64; METRIC_COUNT],
}

#[derive(Clone, Debug)]
struct Trade {
    entry_price: f64,
    stop_loss: Option<f64>,
    position_size: f64,
    pnl_multiplier: f64,
    close_price: f64,
    profit_loss: f64,
    closed_position_size: f64,
    extreme_price: f64,
    has_close_date: bool,
    has_close_price: bool,
    has_profit_loss: bool,
    has_closed_position_size: bool,
    has_extreme: bool,
    rejected: bool,
    is_long: bool,
    close_reason: String,
    quote: String,
}

#[derive(Clone, Copy)]
struct ExecutionConfig {
    slippage_pips: f64,
    pip_size: f64,
    slippage_enabled: bool,
}

pub struct StressMetricsResult {
    pub baseline: StressMetrics,
    pub scenario: StressMetrics,
}

pub fn calculate_fluctuation_stress_metrics(
    result_json: &str,
    stress_parameter: f64,
) -> Result<StressMetricsResult, StressMetricsError> {
    if result_json.is_empty() || !stress_parameter.is_finite() || stress_parameter < 0.0 {
        return Err(StressMetricsError::InvalidInput);
    }

    // Parse the prepared pair or overall evaluation once for both metric populations.
    let envelope: Value = serde_json::from_str(result_json)
        .map_err(|_| StressMetricsError::InvalidValue("result_json".to_owned()))?;
    let result = resolve_result(&envelope)?;
    let initial_capital = required_number(result, "initial_capital", "initial_capital")?;
    if initial_capital <= 0.0 {
        return Err(StressMetricsError::InvalidValue(
            "initial_capital".to_owned(),
        ));
    }
    let orders = result
        .get("order_history")
        .and_then(Value::as_array)
        .ok_or_else(|| StressMetricsError::InvalidValue("order_history".to_owned()))?;
    let execution = parse_execution_config(result)?;
    let fallback_quote = parse_result_quote(result)?;

    let mut baseline_trades = Vec::with_capacity(orders.len());
    let mut scenario_trades = Vec::with_capacity(orders.len());
    for (index, order) in orders.iter().enumerate() {
        let trade = parse_trade(order, &format!("order_history[{index}]"))?;
        baseline_trades.push(trade.clone());
        if trade.rejected {
            scenario_trades.push(trade);
            continue;
        }
        scenario_trades.push(calculate_stressed_trade(
            trade,
            stress_parameter,
            execution,
            &fallback_quote,
        )?);
    }

    let baseline = calculate_metrics(&baseline_trades, initial_capital)?;
    let scenario = calculate_metrics(&scenario_trades, initial_capital)?;
    Ok(StressMetricsResult { baseline, scenario })
}

fn resolve_result(envelope: &Value) -> Result<&Value, StressMetricsError> {
    if !envelope.is_object() {
        return Err(StressMetricsError::InvalidValue("result".to_owned()));
    }
    if let Some(pair_runs) = envelope.get("pair_runs") {
        let pair_runs = pair_runs
            .as_array()
            .filter(|pair_runs| pair_runs.len() == 1)
            .ok_or_else(|| StressMetricsError::InvalidValue("pair_runs".to_owned()))?;
        return pair_runs
            .first()
            .and_then(|pair_run| pair_run.get("result"))
            .filter(|result| result.is_object())
            .ok_or_else(|| StressMetricsError::InvalidValue("pair_runs[0].result".to_owned()));
    }
    if let Some(result) = envelope.get("result") {
        return result
            .as_object()
            .map(|_| result)
            .ok_or_else(|| StressMetricsError::InvalidValue("result".to_owned()));
    }
    Ok(envelope)
}

fn parse_execution_config(result: &Value) -> Result<ExecutionConfig, StressMetricsError> {
    let mut config = ExecutionConfig {
        slippage_pips: 0.0,
        pip_size: 0.0,
        slippage_enabled: false,
    };
    let Some(execution) = result.get("execution_config") else {
        return Ok(config);
    };
    if execution.is_null() {
        return Ok(config);
    }
    if !execution.is_object() {
        return Err(StressMetricsError::InvalidValue(
            "execution_config".to_owned(),
        ));
    }

    if let Some(enabled) = execution.get("slippage_enabled") {
        if !enabled.is_null() {
            config.slippage_enabled = boolean_value(enabled, "execution_config.slippage_enabled")?;
        }
    }
    if let Some(pips) = execution.get("slippage_pips") {
        config.slippage_pips = number_value(pips, "execution_config.slippage_pips")?;
    }
    if config.slippage_pips < 0.0 {
        return Err(StressMetricsError::InvalidValue(
            "execution_config.slippage_pips".to_owned(),
        ));
    }
    if let Some(pip_size) = execution.get("slippage_pip_size") {
        if let Some(pip_size) = pip_size.as_f64() {
            if !pip_size.is_finite() {
                return Err(StressMetricsError::InvalidValue(
                    "execution_config.slippage_pip_size".to_owned(),
                ));
            }
            config.pip_size = if pip_size > 0.0 { pip_size } else { 0.0 };
        } else if !pip_size.is_null() {
            return Err(StressMetricsError::InvalidValue(
                "execution_config.slippage_pip_size".to_owned(),
            ));
        }
    }
    Ok(config)
}

fn parse_result_quote(result: &Value) -> Result<String, StressMetricsError> {
    let Some(pair) = optional_text(result, "pair", "pair")? else {
        return Ok(String::new());
    };
    let quote = quote_from_pair(&pair);
    if pair.contains('/') && quote.is_empty() {
        return Err(StressMetricsError::InvalidValue("pair".to_owned()));
    }
    Ok(quote)
}

fn parse_trade(value: &Value, path: &str) -> Result<Trade, StressMetricsError> {
    if !value.is_object() {
        return Err(StressMetricsError::InvalidValue(path.to_owned()));
    }
    let rejected = match value.get("portfolio_entry_rejected") {
        None => false,
        Some(Value::Bool(rejected)) => *rejected,
        _ => {
            return Err(StressMetricsError::InvalidValue(format!(
                "{path}.portfolio_entry_rejected"
            )));
        }
    };
    if rejected {
        return Ok(Trade {
            entry_price: 0.0,
            stop_loss: None,
            position_size: 0.0,
            pnl_multiplier: 1.0,
            close_price: 0.0,
            profit_loss: 0.0,
            closed_position_size: 0.0,
            extreme_price: 0.0,
            has_close_date: false,
            has_close_price: false,
            has_profit_loss: false,
            has_closed_position_size: false,
            has_extreme: false,
            rejected: true,
            is_long: false,
            close_reason: String::new(),
            quote: String::new(),
        });
    }

    let signal = required_text(value, "signal", &format!("{path}.signal"))?;
    let is_long = match signal.as_str() {
        "long" => true,
        "short" => false,
        _ => {
            return Err(StressMetricsError::InvalidValue(format!("{path}.signal")));
        }
    };
    let entry_price = required_number(value, "entry_price", &format!("{path}.entry_price"))?;
    let position_size = required_number(value, "position_size", &format!("{path}.position_size"))?;
    if position_size < 0.0 {
        return Err(StressMetricsError::InvalidValue(format!(
            "{path}.position_size"
        )));
    }
    let pnl_multiplier = match value.get("pnl_multiplier") {
        None => 1.0,
        Some(multiplier) => number_value(multiplier, &format!("{path}.pnl_multiplier"))?,
    };
    if pnl_multiplier <= 0.0 {
        return Err(StressMetricsError::InvalidValue(format!(
            "{path}.pnl_multiplier"
        )));
    }

    let has_close_date = match value.get("close_date") {
        None | Some(Value::Null) => false,
        Some(Value::String(_)) => true,
        _ => {
            return Err(StressMetricsError::InvalidValue(format!(
                "{path}.close_date"
            )));
        }
    };
    if has_close_date && position_size <= 0.0 {
        return Err(StressMetricsError::InvalidValue(format!(
            "{path}.position_size"
        )));
    }
    let (has_stop_loss, stop_loss) =
        optional_number_field(value, "stop_loss", &format!("{path}.stop_loss"))?;
    let close_reason =
        optional_text(value, "close_reason", &format!("{path}.close_reason"))?.unwrap_or_default();
    let (has_close_price, close_price) =
        optional_number_field(value, "close_price", &format!("{path}.close_price"))?;
    let (has_profit_loss, profit_loss) =
        optional_number_field(value, "profit_loss", &format!("{path}.profit_loss"))?;
    let (has_closed_position_size, closed_position_size) = optional_number_field(
        value,
        "closed_position_size",
        &format!("{path}.closed_position_size"),
    )?;
    if has_closed_position_size && closed_position_size < 0.0 {
        return Err(StressMetricsError::InvalidValue(format!(
            "{path}.closed_position_size"
        )));
    }

    let pair = optional_text(value, "pair", &format!("{path}.pair"))?.unwrap_or_default();
    let quote = quote_from_pair(&pair);
    if pair.contains('/') && quote.is_empty() {
        return Err(StressMetricsError::InvalidValue(format!("{path}.pair")));
    }
    let baseline_profit = has_profit_loss && profit_loss > 0.0;
    let extreme_field = if baseline_profit {
        "adverse_extreme"
    } else {
        "favorable_extreme"
    };
    let fallback_field = if baseline_profit {
        "closest_to_stop_loss"
    } else {
        "closest_to_take_profit"
    };
    let extreme = match parse_extreme(value.get(extreme_field), &format!("{path}.{extreme_field}"))?
    {
        Some(extreme) => Some(extreme),
        None => parse_extreme(
            value.get(fallback_field),
            &format!("{path}.{fallback_field}"),
        )?,
    };
    let (has_extreme, extreme_price) = extreme.unwrap_or((false, 0.0));

    Ok(Trade {
        entry_price,
        stop_loss: has_stop_loss.then_some(stop_loss),
        position_size,
        pnl_multiplier,
        close_price,
        profit_loss,
        closed_position_size,
        extreme_price,
        has_close_date,
        has_close_price,
        has_profit_loss,
        has_closed_position_size,
        has_extreme,
        rejected: false,
        is_long,
        close_reason,
        quote,
    })
}

fn calculate_stressed_trade(
    mut trade: Trade,
    stress_parameter: f64,
    execution: ExecutionConfig,
    fallback_quote: &str,
) -> Result<Trade, StressMetricsError> {
    if stress_parameter <= 0.0
        || !trade.has_close_date
        || !trade.has_close_price
        || !trade.has_extreme
    {
        return Ok(trade);
    }

    let excursion = (trade.entry_price - trade.extreme_price).abs();
    let distance = stress_parameter * excursion;
    if !distance.is_finite() {
        return Err(StressMetricsError::Overflow);
    }
    let direction = if trade.is_long { 1.0 } else { -1.0 };
    let stressed_price = trade.close_price - direction * distance;
    if !stressed_price.is_finite() {
        return Err(StressMetricsError::Overflow);
    }
    let stop_loss = trade
        .stop_loss
        .filter(|stop_loss| direction * (stressed_price - stop_loss) <= 0.0);
    let stop_hit = stop_loss.is_some();

    let resolved_pip_size = if execution.pip_size > 0.0 {
        execution.pip_size
    } else {
        let quote = if trade.quote.is_empty() {
            fallback_quote
        } else {
            &trade.quote
        };
        if quote.eq_ignore_ascii_case("JPY") {
            0.01
        } else {
            0.0001
        }
    };
    let slippage = if execution.slippage_enabled {
        execution.slippage_pips * resolved_pip_size
    } else {
        0.0
    };
    if !slippage.is_finite() {
        return Err(StressMetricsError::Overflow);
    }
    let scenario_close_price =
        stop_loss.map_or(stressed_price, |stop_loss| stop_loss - direction * slippage);
    let exit_delta = scenario_close_price - trade.close_price;
    trade.close_reason = if stop_hit { "stop_loss" } else { "stress_test" }.to_owned();

    if trade.has_profit_loss {
        let closed_size = if trade.has_closed_position_size {
            trade.closed_position_size
        } else {
            trade.position_size
        };
        trade.profit_loss += direction * exit_delta * closed_size * trade.pnl_multiplier;
        if !trade.profit_loss.is_finite() {
            return Err(StressMetricsError::Overflow);
        }
    }
    Ok(trade)
}

fn calculate_metrics(
    trades: &[Trade],
    initial_capital: f64,
) -> Result<StressMetrics, StressMetricsError> {
    let mut net_profit = 0.0;
    let mut gross_profit = 0.0;
    let mut gross_loss = 0.0;
    let mut max_drawdown: f64 = 0.0;
    let mut trade_count = 0.0;
    let mut stop_loss_count = 0.0;
    let mut take_profit_count = 0.0;
    let mut stress_test_count = 0.0;
    let mut other_exit_count = 0.0;
    let mut profitable_count = 0.0;
    let mut losing_count = 0.0;
    let mut breakeven_count = 0.0;
    let mut profitable_stress_count = 0.0;
    let mut losing_stress_count = 0.0;
    let mut breakeven_stress_count = 0.0;
    let mut capital = initial_capital;
    let mut peak_capital = initial_capital;

    for trade in trades {
        if trade.rejected || !trade.has_close_date || !trade.has_profit_loss {
            continue;
        }
        let profit_loss = trade.profit_loss;
        net_profit += profit_loss;
        if profit_loss > 0.0 {
            gross_profit += profit_loss;
            profitable_count += 1.0;
        } else if profit_loss < 0.0 {
            gross_loss -= profit_loss;
            losing_count += 1.0;
        } else {
            breakeven_count += 1.0;
        }
        trade_count += 1.0;

        match trade.close_reason.as_str() {
            "stop_loss" => stop_loss_count += 1.0,
            "take_profit" => take_profit_count += 1.0,
            "stress_test" => stress_test_count += 1.0,
            _ => other_exit_count += 1.0,
        }
        if trade.close_reason == "stress_test" {
            if profit_loss > 0.0 {
                profitable_stress_count += 1.0;
            } else if profit_loss < 0.0 {
                losing_stress_count += 1.0;
            } else {
                breakeven_stress_count += 1.0;
            }
        }

        capital += profit_loss;
        peak_capital = peak_capital.max(capital);
        max_drawdown = max_drawdown.max(peak_capital - capital);
    }

    let expectancy = if trade_count > 0.0 {
        net_profit / trade_count
    } else {
        0.0
    };
    let (has_profit_factor, profit_factor) = if gross_loss > 0.0 {
        (true, gross_profit / gross_loss)
    } else if gross_profit == 0.0 {
        (true, 0.0)
    } else {
        (false, 0.0)
    };
    let values = [
        net_profit,
        expectancy,
        profit_factor,
        max_drawdown,
        trade_count,
        stop_loss_count,
        take_profit_count,
        stress_test_count,
        other_exit_count,
        profitable_count,
        losing_count,
        breakeven_count,
        profitable_stress_count,
        losing_stress_count,
        breakeven_stress_count,
        frequency(stop_loss_count, trade_count),
        frequency(take_profit_count, trade_count),
        frequency(stress_test_count, trade_count),
        frequency(other_exit_count, trade_count),
        frequency(profitable_count, trade_count),
        frequency(losing_count, trade_count),
        frequency(breakeven_count, trade_count),
        frequency(profitable_stress_count, stress_test_count),
        frequency(losing_stress_count, stress_test_count),
        frequency(breakeven_stress_count, stress_test_count),
    ];
    if values.iter().any(|value| !value.is_finite()) {
        return Err(StressMetricsError::Overflow);
    }
    Ok(StressMetrics {
        has_profit_factor,
        values,
    })
}

fn frequency(count: f64, denominator: f64) -> f64 {
    if denominator > 0.0 {
        count / denominator * 100.0
    } else {
        0.0
    }
}

fn parse_extreme(
    value: Option<&Value>,
    path: &str,
) -> Result<Option<(bool, f64)>, StressMetricsError> {
    match value {
        None | Some(Value::Null) => Ok(None),
        Some(value) => {
            let price = value
                .get("price")
                .ok_or_else(|| StressMetricsError::InvalidValue(format!("{path}.price")))
                .and_then(|price| number_value(price, &format!("{path}.price")))?;
            Ok(Some((true, price)))
        }
    }
}

fn optional_number_field(
    value: &Value,
    key: &str,
    path: &str,
) -> Result<(bool, f64), StressMetricsError> {
    match value.get(key) {
        None | Some(Value::Null) => Ok((false, 0.0)),
        Some(value) => number_value(value, path).map(|number| (true, number)),
    }
}

fn required_number(value: &Value, key: &str, path: &str) -> Result<f64, StressMetricsError> {
    value
        .get(key)
        .ok_or_else(|| StressMetricsError::InvalidValue(path.to_owned()))
        .and_then(|value| number_value(value, path))
}

fn number_value(value: &Value, path: &str) -> Result<f64, StressMetricsError> {
    value
        .as_f64()
        .filter(|number| number.is_finite())
        .ok_or_else(|| StressMetricsError::InvalidValue(path.to_owned()))
}

fn boolean_value(value: &Value, path: &str) -> Result<bool, StressMetricsError> {
    match value {
        Value::Bool(value) => Ok(*value),
        Value::Number(value) => match value.as_i64() {
            Some(0) => Ok(false),
            Some(1) => Ok(true),
            _ => Err(StressMetricsError::InvalidValue(path.to_owned())),
        },
        Value::String(value) => match value.as_str() {
            "0" => Ok(false),
            "1" => Ok(true),
            _ => Err(StressMetricsError::InvalidValue(path.to_owned())),
        },
        _ => Err(StressMetricsError::InvalidValue(path.to_owned())),
    }
}

fn required_text(value: &Value, key: &str, path: &str) -> Result<String, StressMetricsError> {
    value
        .get(key)
        .and_then(Value::as_str)
        .map(str::to_owned)
        .ok_or_else(|| StressMetricsError::InvalidValue(path.to_owned()))
}

fn optional_text(
    value: &Value,
    key: &str,
    path: &str,
) -> Result<Option<String>, StressMetricsError> {
    match value.get(key) {
        None | Some(Value::Null) => Ok(None),
        Some(Value::String(text)) => Ok(Some(text.clone())),
        _ => Err(StressMetricsError::InvalidValue(path.to_owned())),
    }
}

fn quote_from_pair(pair: &str) -> String {
    let Some((base, quote)) = pair.split_once('/') else {
        return String::new();
    };
    if base.is_empty() || quote.is_empty() || quote.contains('/') {
        return String::new();
    }
    quote.to_owned()
}
