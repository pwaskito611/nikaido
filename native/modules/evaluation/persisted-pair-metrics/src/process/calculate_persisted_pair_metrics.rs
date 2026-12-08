use chrono::NaiveDateTime;
use performance_metrics::action::calculate_performance_metrics_action::{
    ActionError, calculate_performance_metrics_action,
};
use performance_metrics::kernel::config_input_parser::{Movement, PerformanceMetricsInput, Trade};
use serde_json::Value;

#[derive(Debug, PartialEq, Eq)]
pub enum PersistedPairMetricsError {
    InvalidResult,
    InvalidTrade,
    InvalidMetricsInput,
    Overflow,
}

pub fn calculate_persisted_pair_metrics(
    result_json: &str,
) -> Result<
    performance_metrics::process::calculate_performance_metrics::PerformanceMetrics,
    PersistedPairMetricsError,
> {
    let result: Value =
        serde_json::from_str(result_json).map_err(|_| PersistedPairMetricsError::InvalidResult)?;
    if !result.is_object() {
        return Err(PersistedPairMetricsError::InvalidResult);
    }
    let initial_capital = number(result.get("initial_capital"))
        .filter(|value| *value > 0.0)
        .ok_or(PersistedPairMetricsError::InvalidMetricsInput)?;
    let orders = result
        .get("order_history")
        .and_then(Value::as_array)
        .ok_or(PersistedPairMetricsError::InvalidResult)?;
    let mut trades = Vec::with_capacity(orders.len());
    let mut movements = Vec::new();

    for (order_index, order) in orders.iter().enumerate() {
        let close_date = order.get("close_date");
        let is_closed = close_date.is_some_and(|date| !date.is_null());
        let rejected = order
            .get("portfolio_entry_rejected")
            .and_then(Value::as_bool)
            .unwrap_or(false);
        let profit_loss = number(order.get("profit_loss"));
        trades.push(Trade {
            profit_loss: profit_loss.unwrap_or(0.0),
            has_profit_loss: profit_loss.is_some(),
            is_closed,
            portfolio_entry_rejected: rejected,
        });

        let order_index =
            u64::try_from(order_index).map_err(|_| PersistedPairMetricsError::Overflow)?;
        let fills = order.get("exit_fills");
        if fills.is_some_and(|value| !value.is_array()) {
            return Err(PersistedPairMetricsError::InvalidResult);
        }
        if let Some(fills) = fills.and_then(Value::as_array)
            && !fills.is_empty()
        {
            for (fill_index, fill) in fills.iter().enumerate() {
                let Some(capital_after) = number(fill.get("capital_after")) else {
                    continue;
                };
                let timestamp_micros = timestamp_micros(fill.get("date"))?;
                movements.push(Movement {
                    timestamp_micros,
                    order_index,
                    fill_index: u64::try_from(fill_index)
                        .map_err(|_| PersistedPairMetricsError::Overflow)?,
                    capital_after,
                    portfolio_entry_rejected: rejected,
                });
            }
            continue;
        }

        if is_closed && let Some(capital_after) = number(order.get("capital_after_close")) {
            movements.push(Movement {
                timestamp_micros: timestamp_micros(close_date)?,
                order_index,
                fill_index: 0,
                capital_after,
                portfolio_entry_rejected: rejected,
            });
        }
    }

    let input = PerformanceMetricsInput {
        initial_capital,
        trades,
        movements,
    };
    calculate_performance_metrics_action(&input).map_err(map_action_error)
}

fn number(value: Option<&Value>) -> Option<f64> {
    value
        .and_then(Value::as_f64)
        .filter(|number| number.is_finite())
}

fn timestamp_micros(value: Option<&Value>) -> Result<i64, PersistedPairMetricsError> {
    let value = value
        .and_then(Value::as_str)
        .ok_or(PersistedPairMetricsError::InvalidResult)?;
    let datetime = value
        .get(..19)
        .ok_or(PersistedPairMetricsError::InvalidResult)?;
    let separator = value
        .as_bytes()
        .get(10)
        .ok_or(PersistedPairMetricsError::InvalidResult)?;
    if separator != &b' ' && separator != &b'T' {
        return Err(PersistedPairMetricsError::InvalidResult);
    }
    let datetime = datetime.replace('T', " ");
    let datetime = NaiveDateTime::parse_from_str(&datetime, "%Y-%m-%d %H:%M:%S")
        .map_err(|_| PersistedPairMetricsError::InvalidResult)?;

    let fraction = value
        .get(19..)
        .ok_or(PersistedPairMetricsError::InvalidResult)?;
    let mut micros = 0_i64;
    let mut digits = 0;
    if let Some(fraction) = fraction.strip_prefix('.') {
        for digit in fraction.bytes().take_while(u8::is_ascii_digit).take(6) {
            micros = micros * 10 + i64::from(digit - b'0');
            digits += 1;
        }
    }
    while digits < 6 {
        micros *= 10;
        digits += 1;
    }

    datetime
        .and_utc()
        .timestamp_micros()
        .checked_add(micros)
        .ok_or(PersistedPairMetricsError::Overflow)
}

fn map_action_error(error: ActionError) -> PersistedPairMetricsError {
    match error {
        ActionError::InvalidInput => PersistedPairMetricsError::InvalidMetricsInput,
        ActionError::InvalidTrade => PersistedPairMetricsError::InvalidTrade,
        ActionError::Overflow => PersistedPairMetricsError::Overflow,
    }
}
