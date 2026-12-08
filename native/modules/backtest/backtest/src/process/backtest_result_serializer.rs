use crate::process::run_backtest_runtime::BacktestRuntimeResult;
use crate::repo::market_data_snapshot::MarketDataSnapshot;

#[derive(Debug, PartialEq, Eq)]
pub enum SerializerError {
    InvalidTimestamp,
    InvalidExecutionConfiguration,
    InvalidResultShape,
}

/// Build the result object consumed by Laravel and persisted for pair runs.
pub fn serialize_backtest_result(
    snapshot: &MarketDataSnapshot,
    from: &str,
    to: &str,
    execution_config_json: &str,
    result: &BacktestRuntimeResult,
) -> Result<serde_json::Value, SerializerError> {
    // Validate the legacy timestamp shape before producing persisted output.
    let from = timestamp_second(from)?;
    let to = timestamp_second(to)?;
    // Keep result JSON numeric and let serde escape user/database strings.
    let mut payload =
        serde_json::to_value(result).map_err(|_| SerializerError::InvalidResultShape)?;
    let object = payload
        .as_object_mut()
        .ok_or(SerializerError::InvalidResultShape)?;
    if let Some(orders) = object
        .get_mut("order_history")
        .and_then(serde_json::Value::as_array_mut)
    {
        for order in orders {
            if let Some(fields) = order.as_object_mut() {
                fields.remove("_entry_decision_index");
            }
        }
    }
    // Restore the metadata fields expected by existing Laravel consumers.
    let contract_size = fixed_to_f64(snapshot.contract_size);
    let quantity_multiplier = if snapshot.quantity_unit == "units" {
        1.0
    } else {
        contract_size
    };
    let units_per_lot = if snapshot.quantity_unit == "lot" {
        contract_size
    } else {
        1.0
    };
    object.insert(
        "pair".to_string(),
        serde_json::Value::String(format!("{}/{}", snapshot.base, snapshot.quote)),
    );
    object.insert(
        "timeframe".to_string(),
        serde_json::Value::String(snapshot.timeframe_name.clone()),
    );
    object.insert("from".to_string(), serde_json::Value::String(from));
    object.insert("to".to_string(), serde_json::Value::String(to));
    object.insert(
        "initial_capital".to_string(),
        serde_json::Value::from(result.initial_capital),
    );
    object.insert(
        "quantity_unit".to_string(),
        serde_json::Value::String(snapshot.quantity_unit.clone()),
    );
    object.insert(
        "units_per_lot".to_string(),
        serde_json::Value::from(units_per_lot),
    );
    object.insert(
        "quantity_multiplier".to_string(),
        serde_json::Value::from(quantity_multiplier),
    );
    object.insert(
        "execution_config".to_string(),
        serde_json::from_str(execution_config_json)
            .map_err(|_| SerializerError::InvalidExecutionConfiguration)?,
    );
    Ok(payload)
}

fn timestamp_second(value: &str) -> Result<String, SerializerError> {
    value
        .get(..19)
        .map(str::to_string)
        .ok_or(SerializerError::InvalidTimestamp)
}

#[allow(clippy::cast_precision_loss)]
fn fixed_to_f64(value: i64) -> f64 {
    value as f64 / numerical::fixed_point::SCALE as f64
}

#[cfg(test)]
mod tests {
    use super::{SerializerError, timestamp_second};

    #[test]
    fn timestamp_output_truncates_fractional_seconds_and_rejects_short_values() {
        assert_eq!(
            timestamp_second("2026-01-02 03:04:05.123456"),
            Ok("2026-01-02 03:04:05".to_string())
        );
        assert_eq!(
            timestamp_second("short"),
            Err(SerializerError::InvalidTimestamp)
        );
    }
}
