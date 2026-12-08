use std::collections::HashMap;

use serde_json::{Map, Value, json};
use sqlx::Row;
use sqlx::mysql::MySqlPool;

const PAIR_RUN_BATCH_SIZE: usize = 16;

#[derive(Debug, PartialEq, Eq)]
pub enum RepositoryError {
    InvalidRequest,
    NoEvaluationResults,
    IncompleteResult,
    WorkloadLimitExceeded,
    DatabaseFailure,
}

#[derive(Debug, PartialEq)]
pub struct PersistedPairResult {
    pub id: u64,
    pub pair_name: String,
    pub result: Value,
}

#[derive(Debug)]
struct PairRunReference {
    id: u64,
    pair_name: String,
    configuration: String,
}

pub async fn load_pair_results(
    pool: &MySqlPool,
    run_id: u64,
    pair_run_id: Option<u64>,
    include_decisions: bool,
    maximum_bytes: Option<usize>,
) -> Result<Vec<PersistedPairResult>, RepositoryError> {
    if run_id == 0 || pair_run_id.is_some_and(|id| id == 0) {
        return Err(RepositoryError::InvalidRequest);
    }

    let run_id = i64::try_from(run_id).map_err(|_| RepositoryError::InvalidRequest)?;
    let mut references = Vec::new();
    if let Some(pair_run_id) = pair_run_id {
        let pair_run_id =
            i64::try_from(pair_run_id).map_err(|_| RepositoryError::InvalidRequest)?;
        let reference = load_pair_run_reference(pool, run_id, Some(pair_run_id))
            .await?
            .ok_or(RepositoryError::NoEvaluationResults)?;
        references.push(reference);
    } else {
        load_pair_run_references(pool, run_id, &mut references).await?;
    }
    if references.is_empty() {
        return Err(RepositoryError::NoEvaluationResults);
    }

    let mut results = Vec::with_capacity(references.len());
    let mut estimated_bytes = 16_usize;
    for reference in references {
        let result = load_pair_result(pool, &reference, include_decisions).await?;
        if let Some(maximum_bytes) = maximum_bytes {
            estimated_bytes = estimated_bytes
                .checked_add(
                    serde_json::to_vec(&result.result)
                        .map_err(|_| RepositoryError::IncompleteResult)?
                        .len(),
                )
                .and_then(|bytes| bytes.checked_add(reference.pair_name.len() + 64))
                .ok_or(RepositoryError::WorkloadLimitExceeded)?;
            if estimated_bytes > maximum_bytes {
                return Err(RepositoryError::WorkloadLimitExceeded);
            }
        }
        results.push(result);
    }

    Ok(results)
}

async fn load_pair_run_references(
    pool: &MySqlPool,
    run_id: i64,
    references: &mut Vec<PairRunReference>,
) -> Result<(), RepositoryError> {
    let mut after_id = 0_i64;
    loop {
        let query = format!(
            "SELECT pair_run.id AS id, pair_run.pair_name AS pair_name, \
             CAST(backtest_run.configuration AS CHAR) AS configuration \
             FROM market_type_backtest_pair_run AS pair_run \
             INNER JOIN market_type_backtest_run AS backtest_run \
             ON backtest_run.id = pair_run.run_id \
             WHERE pair_run.run_id = ? \
             AND backtest_run.status IN ('completed', 'completed_with_failures') \
             AND pair_run.status = 'succeeded' AND pair_run.id > ? \
             ORDER BY pair_run.id LIMIT {PAIR_RUN_BATCH_SIZE}"
        );
        let rows = sqlx::query(&query)
            .bind(run_id)
            .bind(after_id)
            .fetch_all(pool)
            .await
            .map_err(|_| RepositoryError::DatabaseFailure)?;
        if rows.is_empty() {
            return Ok(());
        }

        for row in rows {
            let reference = pair_run_reference(&row)?;
            if reference.id
                <= u64::try_from(after_id).map_err(|_| RepositoryError::IncompleteResult)?
            {
                return Err(RepositoryError::IncompleteResult);
            }
            after_id =
                i64::try_from(reference.id).map_err(|_| RepositoryError::IncompleteResult)?;
            references.push(reference);
        }
    }
}

async fn load_pair_run_reference(
    pool: &MySqlPool,
    run_id: i64,
    pair_run_id: Option<i64>,
) -> Result<Option<PairRunReference>, RepositoryError> {
    let row = if let Some(pair_run_id) = pair_run_id {
        sqlx::query(
            "SELECT pair_run.id AS id, pair_run.pair_name AS pair_name, \
             CAST(backtest_run.configuration AS CHAR) AS configuration \
             FROM market_type_backtest_pair_run AS pair_run \
             INNER JOIN market_type_backtest_run AS backtest_run \
             ON backtest_run.id = pair_run.run_id \
             WHERE pair_run.run_id = ? AND pair_run.id = ? \
             AND backtest_run.status IN ('completed', 'completed_with_failures') \
             AND pair_run.status = 'succeeded'",
        )
        .bind(run_id)
        .bind(pair_run_id)
        .fetch_optional(pool)
        .await
    } else {
        sqlx::query(
            "SELECT pair_run.id AS id, pair_run.pair_name AS pair_name, \
             CAST(backtest_run.configuration AS CHAR) AS configuration \
             FROM market_type_backtest_pair_run AS pair_run \
             INNER JOIN market_type_backtest_run AS backtest_run \
             ON backtest_run.id = pair_run.run_id \
             WHERE pair_run.run_id = ? \
             AND backtest_run.status IN ('completed', 'completed_with_failures') \
             AND pair_run.status = 'succeeded' \
             ORDER BY pair_run.id LIMIT 1",
        )
        .bind(run_id)
        .fetch_optional(pool)
        .await
    }
    .map_err(|_| RepositoryError::DatabaseFailure)?;

    row.as_ref().map(pair_run_reference).transpose()
}

fn pair_run_reference(row: &sqlx::mysql::MySqlRow) -> Result<PairRunReference, RepositoryError> {
    let id: u64 = row
        .try_get("id")
        .map_err(|_| RepositoryError::IncompleteResult)?;
    let pair_name: String = row
        .try_get("pair_name")
        .map_err(|_| RepositoryError::IncompleteResult)?;
    let configuration: String = row
        .try_get("configuration")
        .map_err(|_| RepositoryError::IncompleteResult)?;
    if id == 0 || pair_name.is_empty() || configuration.is_empty() {
        return Err(RepositoryError::IncompleteResult);
    }

    Ok(PairRunReference {
        id,
        pair_name,
        configuration,
    })
}

async fn load_pair_result(
    pool: &MySqlPool,
    reference: &PairRunReference,
    include_decisions: bool,
) -> Result<PersistedPairResult, RepositoryError> {
    let summary = load_summary(pool, reference.id).await?;
    let mut order_rows = load_order_rows(pool, reference.id).await?;
    let order_indexes = order_indexes(&order_rows)?;
    let mut fill_indexes = HashMap::new();
    load_fill_rows(
        pool,
        reference.id,
        &mut order_rows,
        &order_indexes,
        &mut fill_indexes,
    )
    .await?;
    load_cost_rows(
        pool,
        reference.id,
        &mut order_rows,
        &order_indexes,
        &fill_indexes,
    )
    .await?;
    load_observation_rows(pool, reference.id, &mut order_rows, &order_indexes).await?;
    let cash_flows = load_json_rows(
        pool,
        "SELECT CAST(JSON_OBJECT( \
             'event_id', event_id, 'order_id', order_key, 'event_type', event_type, \
             'ex_date', ex_date, 'recognized_at', recognized_at, 'quantity', quantity, \
             'amount_per_unit', amount_per_unit, 'amount', amount \
         ) AS CHAR) AS row_json \
         FROM market_type_backtest_cash_flow \
         WHERE pair_run_id = ? ORDER BY recognized_at, id",
        reference.id,
    )
    .await?;
    let decisions = if include_decisions {
        load_json_rows(
            pool,
            "SELECT CAST(JSON_OBJECT( \
                 'pair', pair_run.pair_name, \
                 'candle', JSON_OBJECT( \
                     'id', decision.candle_id, 'pair_id', decision.pair_id, \
                     'timeframe_type_id', decision.timeframe_type_id, \
                     'price_date', decision.candle_at, \
                     'intrabar_phase', decision.intrabar_phase, \
                     'open', decision.open, 'high', decision.high, 'low', decision.low, \
                     'close', decision.close, 'mid_low', decision.mid_low, \
                     'midpoint', decision.midpoint, 'mid_high', decision.mid_high, \
                     'source_high', decision.source_high, 'source_low', decision.source_low, \
                     'bid_open', decision.bid_open, 'bid_high', decision.bid_high, \
                     'bid_low', decision.bid_low, 'bid_close', decision.bid_close, \
                     'bid_mid_low', decision.bid_mid_low, 'bid_midpoint', decision.bid_midpoint, \
                     'bid_mid_high', decision.bid_mid_high, \
                     'ask_open', decision.ask_open, 'ask_high', decision.ask_high, \
                     'ask_low', decision.ask_low, 'ask_close', decision.ask_close, \
                     'ask_mid_low', decision.ask_mid_low, 'ask_midpoint', decision.ask_midpoint, \
                     'ask_mid_high', decision.ask_mid_high, 'volume', decision.volume, \
                     'volume_type', decision.volume_type \
                 ), \
                 'result', IF(decision.result = 1, TRUE, FALSE), \
                 'signal', decision.`signal`, 'quantity', decision.quantity, \
                 'quantity_unit', decision.quantity_unit, 'stop_loss', decision.stop_loss, \
                 'take_profit', decision.take_profit, \
                 'entry_order_status', decision.entry_order_status, \
                 'entry_limit_price', decision.entry_limit_price, \
                 'entry_rejection_reason', decision.entry_rejection_reason \
             ) AS CHAR) AS row_json \
             FROM market_type_backtest_decision AS decision \
             INNER JOIN market_type_backtest_pair_run AS pair_run \
             ON pair_run.id = decision.pair_run_id \
             WHERE decision.pair_run_id = ? ORDER BY decision.decision_index",
            reference.id,
        )
        .await?
    } else {
        Vec::new()
    };

    normalize_order_booleans(&mut order_rows)?;
    let mut result = Map::new();
    result.insert("pair".to_owned(), json!(reference.pair_name));
    result.insert(
        "timeframe".to_owned(),
        required_member(&summary, "timeframe")?,
    );
    result.insert("from".to_owned(), required_member(&summary, "result_from")?);
    result.insert("to".to_owned(), required_member(&summary, "result_to")?);
    result.insert(
        "initial_capital".to_owned(),
        required_member(&summary, "initial_capital")?,
    );
    result.insert(
        "ending_capital".to_owned(),
        required_member(&summary, "ending_capital")?,
    );
    result.insert(
        "gross_realized_profit_loss".to_owned(),
        required_member(&summary, "gross_realized_profit_loss")?,
    );
    result.insert(
        "realized_profit_loss".to_owned(),
        required_member(&summary, "realized_profit_loss")?,
    );
    result.insert(
        "total_trade_costs".to_owned(),
        required_member(&summary, "total_trade_costs")?,
    );
    result.insert(
        "cash_flow_total".to_owned(),
        required_member(&summary, "cash_flow_total")?,
    );
    result.insert(
        "quantity_unit".to_owned(),
        required_member(&summary, "quantity_unit")?,
    );
    result.insert(
        "units_per_lot".to_owned(),
        required_member(&summary, "units_per_lot")?,
    );
    result.insert(
        "quantity_multiplier".to_owned(),
        required_member(&summary, "quantity_multiplier")?,
    );
    result.insert(
        "evaluated_candle_count".to_owned(),
        required_member(&summary, "evaluated_candle_count")?,
    );
    result.insert(
        "execution_config".to_owned(),
        execution_configuration(&reference.configuration)?,
    );
    result.insert("order_history".to_owned(), Value::Array(order_rows));
    result.insert("cash_flows".to_owned(), Value::Array(cash_flows));
    if include_decisions {
        result.insert("results".to_owned(), Value::Array(decisions));
    }

    Ok(PersistedPairResult {
        id: reference.id,
        pair_name: reference.pair_name.clone(),
        result: Value::Object(result),
    })
}

async fn load_summary(pool: &MySqlPool, pair_run_id: u64) -> Result<Value, RepositoryError> {
    let rows = load_json_rows(
        pool,
        "SELECT CAST(JSON_OBJECT( \
             'initial_capital', initial_capital, 'ending_capital', ending_capital, \
             'gross_realized_profit_loss', gross_realized_profit_loss, \
             'realized_profit_loss', realized_profit_loss, \
             'total_trade_costs', total_trade_costs, 'cash_flow_total', cash_flow_total, \
             'timeframe', timeframe, 'result_from', result_from, 'result_to', result_to, \
             'quantity_unit', quantity_unit, 'units_per_lot', units_per_lot, \
             'quantity_multiplier', quantity_multiplier, \
             'evaluated_candle_count', evaluated_candle_count \
         ) AS CHAR) AS row_json \
         FROM market_type_backtest_pair_summary WHERE pair_run_id = ?",
        pair_run_id,
    )
    .await?;
    if rows.len() != 1 {
        return Err(RepositoryError::IncompleteResult);
    }
    rows.into_iter()
        .next()
        .ok_or(RepositoryError::IncompleteResult)
}

async fn load_order_rows(
    pool: &MySqlPool,
    pair_run_id: u64,
) -> Result<Vec<Value>, RepositoryError> {
    let rows = sqlx::query(
        "SELECT order_history.id AS order_history_id, \
         CAST(JSON_OBJECT( \
             'id', order_history.order_key, 'signal', order_history.`signal`, \
             'open_date', order_history.open_date, 'close_date', order_history.close_date, \
             'entry_price', order_history.entry_price, \
             'entry_price_source', order_history.entry_price_source, \
             'stop_loss', order_history.stop_loss, 'take_profit', order_history.take_profit, \
             'close_reason', order_history.close_reason, 'close_price', order_history.close_price, \
             'strategy_quantity', order_history.strategy_quantity, \
             'quantity_unit', order_history.quantity_unit, \
             'quantity_multiplier', order_history.quantity_multiplier, \
             'pnl_multiplier', order_history.pnl_multiplier, \
             'risk_amount', order_history.risk_amount, \
             'requested_risk_amount', order_history.requested_risk_amount, \
             'position_size', order_history.position_size, \
             'requested_position_size', order_history.requested_position_size, \
             'remaining_entry_quantity', order_history.remaining_entry_quantity, \
             'remaining_position_size', order_history.remaining_position_size, \
             'closed_position_size', order_history.closed_position_size, \
             'cancelled_entry_quantity', order_history.cancelled_entry_quantity, \
             'cancelled_exit_quantity', order_history.cancelled_exit_quantity, \
             'realized_profit_loss', order_history.realized_profit_loss, \
             'gross_realized_profit_loss', order_history.gross_realized_profit_loss, \
             'capital_at_open', order_history.capital_at_open, \
             'profit_loss', order_history.profit_loss, \
             'capital_after_close', order_history.capital_after_close, \
             'requested_initial_margin', order_history.requested_initial_margin, \
             'entry_order_type', order_history.entry_order_type, \
             'entry_status', order_history.entry_status, 'exit_status', order_history.exit_status, \
             'requested_entry_price', order_history.requested_entry_price, \
             'decision_date', order_history.decision_date, \
             'portfolio_entry_rejected', order_history.portfolio_entry_rejected, \
             'portfolio_allocation_factor', order_history.portfolio_allocation_factor, \
             'portfolio_requested_risk_amount', order_history.portfolio_requested_risk_amount, \
             'portfolio_allocated_risk_amount', order_history.portfolio_allocated_risk_amount, \
             'portfolio_rejection_reason', order_history.portfolio_rejection_reason, \
             'entry_spread', order_history.entry_spread, \
             'minimum_spread', order_history.minimum_spread, \
             'maximum_spread', order_history.maximum_spread, \
             'has_observed_spread', order_history.has_observed_spread \
         ) AS CHAR) AS row_json \
         FROM market_type_backtest_order_history AS order_history \
         WHERE order_history.pair_run_id = ? ORDER BY order_history.order_key",
    )
    .bind(pair_run_id)
    .fetch_all(pool)
    .await
    .map_err(|_| RepositoryError::DatabaseFailure)?;

    let mut order_rows = Vec::with_capacity(rows.len());
    for row in rows {
        let mut order = parse_json_column(&row, "row_json")?;
        set_member(&mut order, "entry_fills", Value::Array(Vec::new()))?;
        set_member(&mut order, "exit_fills", Value::Array(Vec::new()))?;
        set_member(&mut order, "trade_costs", Value::Object(Map::new()))?;
        order_rows.push(order);
    }

    Ok(order_rows)
}

async fn load_fill_rows(
    pool: &MySqlPool,
    pair_run_id: u64,
    orders: &mut [Value],
    order_indexes: &HashMap<u64, usize>,
    fill_indexes: &mut HashMap<u64, (usize, String, usize)>,
) -> Result<(), RepositoryError> {
    let rows = sqlx::query(
        "SELECT fill.id AS fill_id, order_history.order_key AS order_key, \
         fill.side, fill.fill_index, \
         CAST(JSON_OBJECT( \
             'quantity', fill.quantity, 'price', fill.price, 'date', fill.filled_at, \
             'source', fill.source, 'requested_quantity', fill.requested_quantity, \
             'remaining_quantity', fill.remaining_quantity, 'fill_ratio', fill.fill_ratio, \
             'status', fill.status, 'gross_profit_loss', fill.gross_profit_loss, \
             'profit_loss', fill.profit_loss, 'capital_after', fill.capital_after, \
             'reason', fill.reason \
         ) AS CHAR) AS row_json \
         FROM market_type_backtest_order_fill AS fill \
         INNER JOIN market_type_backtest_order_history AS order_history \
         ON order_history.id = fill.order_history_id \
         WHERE order_history.pair_run_id = ? \
         ORDER BY fill.order_history_id, fill.side, fill.fill_index",
    )
    .bind(pair_run_id)
    .fetch_all(pool)
    .await
    .map_err(|_| RepositoryError::DatabaseFailure)?;

    for row in rows {
        let fill_id: u64 = row
            .try_get("fill_id")
            .map_err(|_| RepositoryError::IncompleteResult)?;
        let order_key: u64 = row
            .try_get("order_key")
            .map_err(|_| RepositoryError::IncompleteResult)?;
        let side: String = row
            .try_get("side")
            .map_err(|_| RepositoryError::IncompleteResult)?;
        let fill_index: u32 = row
            .try_get("fill_index")
            .map_err(|_| RepositoryError::IncompleteResult)?;
        let order_index = *order_indexes
            .get(&order_key)
            .ok_or(RepositoryError::IncompleteResult)?;
        let fill_index =
            usize::try_from(fill_index).map_err(|_| RepositoryError::IncompleteResult)?;
        let side_field = match side.as_str() {
            "entry" => "entry_fills",
            "exit" => "exit_fills",
            _ => return Err(RepositoryError::IncompleteResult),
        };
        let mut fill = parse_json_column(&row, "row_json")?;
        set_member(&mut fill, "trade_costs", Value::Object(Map::new()))?;
        let order = orders
            .get_mut(order_index)
            .ok_or(RepositoryError::IncompleteResult)?;
        let fills = order
            .get_mut(side_field)
            .and_then(Value::as_array_mut)
            .ok_or(RepositoryError::IncompleteResult)?;
        if fills.len() != fill_index {
            return Err(RepositoryError::IncompleteResult);
        }
        fills.push(fill);
        fill_indexes.insert(fill_id, (order_index, side_field.to_owned(), fill_index));
    }

    Ok(())
}

async fn load_cost_rows(
    pool: &MySqlPool,
    pair_run_id: u64,
    orders: &mut [Value],
    order_indexes: &HashMap<u64, usize>,
    fill_indexes: &HashMap<u64, (usize, String, usize)>,
) -> Result<(), RepositoryError> {
    let rows = sqlx::query(
        "SELECT order_history.order_key AS order_key, costs.order_fill_id, \
         costs.component, CAST(costs.amount AS DOUBLE) AS amount \
         FROM market_type_backtest_trade_cost AS costs \
         INNER JOIN market_type_backtest_order_history AS order_history \
         ON order_history.id = costs.order_history_id \
         WHERE order_history.pair_run_id = ? ORDER BY costs.id",
    )
    .bind(pair_run_id)
    .fetch_all(pool)
    .await
    .map_err(|_| RepositoryError::DatabaseFailure)?;

    for row in rows {
        let order_key: u64 = row
            .try_get("order_key")
            .map_err(|_| RepositoryError::IncompleteResult)?;
        let order_index = *order_indexes
            .get(&order_key)
            .ok_or(RepositoryError::IncompleteResult)?;
        let component: String = row
            .try_get("component")
            .map_err(|_| RepositoryError::IncompleteResult)?;
        let amount: f64 = row
            .try_get("amount")
            .map_err(|_| RepositoryError::IncompleteResult)?;
        let order = orders
            .get_mut(order_index)
            .ok_or(RepositoryError::IncompleteResult)?;
        let order_fill_id: Option<u64> = row
            .try_get("order_fill_id")
            .map_err(|_| RepositoryError::IncompleteResult)?;
        let costs = if let Some(fill_id) = order_fill_id {
            let (fill_order_index, side_field, fill_index) = fill_indexes
                .get(&fill_id)
                .ok_or(RepositoryError::IncompleteResult)?;
            if *fill_order_index != order_index {
                return Err(RepositoryError::IncompleteResult);
            }
            order
                .get_mut(side_field)
                .and_then(Value::as_array_mut)
                .and_then(|fills| fills.get_mut(*fill_index))
                .and_then(|fill| fill.get_mut("trade_costs"))
                .and_then(Value::as_object_mut)
                .ok_or(RepositoryError::IncompleteResult)?
        } else {
            order
                .get_mut("trade_costs")
                .and_then(Value::as_object_mut)
                .ok_or(RepositoryError::IncompleteResult)?
        };
        if costs.insert(component, json!(amount)).is_some() {
            return Err(RepositoryError::IncompleteResult);
        }
    }

    Ok(())
}

async fn load_observation_rows(
    pool: &MySqlPool,
    pair_run_id: u64,
    orders: &mut [Value],
    order_indexes: &HashMap<u64, usize>,
) -> Result<(), RepositoryError> {
    let rows = sqlx::query(
        "SELECT order_history.order_key AS order_key, observation.observation_type, \
         CAST(JSON_OBJECT( \
             'price', observation.price, 'date', observation.observed_at, \
             'source', observation.source, 'distance', observation.distance \
         ) AS CHAR) AS row_json \
         FROM market_type_backtest_order_observation AS observation \
         INNER JOIN market_type_backtest_order_history AS order_history \
         ON order_history.id = observation.order_history_id \
         WHERE order_history.pair_run_id = ? ORDER BY observation.order_history_id",
    )
    .bind(pair_run_id)
    .fetch_all(pool)
    .await
    .map_err(|_| RepositoryError::DatabaseFailure)?;

    for row in rows {
        let order_key: u64 = row
            .try_get("order_key")
            .map_err(|_| RepositoryError::IncompleteResult)?;
        let order_index = *order_indexes
            .get(&order_key)
            .ok_or(RepositoryError::IncompleteResult)?;
        let observation_type: String = row
            .try_get("observation_type")
            .map_err(|_| RepositoryError::IncompleteResult)?;
        let observation = parse_json_column(&row, "row_json")?;
        let order = orders
            .get_mut(order_index)
            .ok_or(RepositoryError::IncompleteResult)?;
        let order_object = order
            .as_object_mut()
            .ok_or(RepositoryError::IncompleteResult)?;
        if order_object.insert(observation_type, observation).is_some() {
            return Err(RepositoryError::IncompleteResult);
        }
    }

    Ok(())
}

fn order_indexes(orders: &[Value]) -> Result<HashMap<u64, usize>, RepositoryError> {
    let mut indexes = HashMap::with_capacity(orders.len());
    for (index, order) in orders.iter().enumerate() {
        let order_key = member_u64(order, "id")?;
        if indexes.insert(order_key, index).is_some() {
            return Err(RepositoryError::IncompleteResult);
        }
    }

    Ok(indexes)
}

fn normalize_order_booleans(orders: &mut [Value]) -> Result<(), RepositoryError> {
    for order in orders {
        normalize_boolean(order, "portfolio_entry_rejected")?;
        normalize_nullable_boolean(order, "has_observed_spread")?;
    }

    Ok(())
}

fn normalize_nullable_boolean(value: &mut Value, field: &str) -> Result<(), RepositoryError> {
    match value.get(field) {
        Some(Value::Null) => Ok(()),
        Some(_) => normalize_boolean(value, field),
        None => Err(RepositoryError::IncompleteResult),
    }
}

fn normalize_boolean(value: &mut Value, field: &str) -> Result<(), RepositoryError> {
    let member = value.get(field).ok_or(RepositoryError::IncompleteResult)?;
    let boolean = match member {
        Value::Bool(value) => *value,
        Value::Number(number) if number.as_i64() == Some(0) => false,
        Value::Number(number) if number.as_i64() == Some(1) => true,
        _ => return Err(RepositoryError::IncompleteResult),
    };
    set_member(value, field, Value::Bool(boolean))
}

fn execution_configuration(configuration: &str) -> Result<Value, RepositoryError> {
    let configuration: Value =
        serde_json::from_str(configuration).map_err(|_| RepositoryError::IncompleteResult)?;
    let source = configuration
        .as_object()
        .ok_or(RepositoryError::IncompleteResult)?;
    let mut execution = Map::new();
    for (key, default) in [
        ("slippage_enabled", json!(false)),
        ("slippage_mode", json!("fixed")),
        ("slippage_direction", json!("adverse_only")),
        ("slippage_unit", json!("pips")),
        ("fixed_slippage", json!(0)),
        ("slippage_pips", json!(0)),
        ("slippage_pip_size", Value::Null),
        ("base_slippage", json!(0)),
        ("volatility_factor", json!(0)),
        ("volume_impact_factor", json!(0)),
        ("spread_factor", json!(0)),
        ("maximum_slippage", json!(10)),
        ("minimum_slippage", json!(0)),
        ("distribution", json!("uniform")),
        ("mean", json!(0)),
        ("standard_deviation", json!(1)),
        ("random_seed", Value::Null),
        ("partial_fill_enabled", json!(false)),
        ("partial_fill_mode", json!("fixed")),
        ("partial_fill_ratio", json!(1)),
        ("max_participation_rate", json!(0.1)),
        ("volume_source", json!("traded_volume")),
        ("execution_volume_period", json!("candle")),
        ("unfilled_order_policy", json!("keep")),
        ("trade_costs", json!({"enabled": false, "components": {}})),
        ("include_cash_flows", json!(false)),
    ] {
        execution.insert(key.to_owned(), source.get(key).cloned().unwrap_or(default));
    }

    Ok(Value::Object(execution))
}

async fn load_json_rows(
    pool: &MySqlPool,
    statement: &str,
    pair_run_id: u64,
) -> Result<Vec<Value>, RepositoryError> {
    let rows = sqlx::query(statement)
        .bind(pair_run_id)
        .fetch_all(pool)
        .await
        .map_err(|_| RepositoryError::DatabaseFailure)?;
    rows.iter()
        .map(|row| parse_json_column(row, "row_json"))
        .collect()
}

fn parse_json_column(row: &sqlx::mysql::MySqlRow, column: &str) -> Result<Value, RepositoryError> {
    let json: String = row
        .try_get(column)
        .map_err(|_| RepositoryError::IncompleteResult)?;
    serde_json::from_str(&json).map_err(|_| RepositoryError::IncompleteResult)
}

fn required_member(value: &Value, field: &str) -> Result<Value, RepositoryError> {
    value
        .get(field)
        .cloned()
        .ok_or(RepositoryError::IncompleteResult)
}

fn member_u64(value: &Value, field: &str) -> Result<u64, RepositoryError> {
    value
        .get(field)
        .and_then(Value::as_u64)
        .ok_or(RepositoryError::IncompleteResult)
}

fn set_member(value: &mut Value, field: &str, member: Value) -> Result<(), RepositoryError> {
    value
        .as_object_mut()
        .ok_or(RepositoryError::IncompleteResult)?
        .insert(field.to_owned(), member);
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::{RepositoryError, normalize_order_booleans};
    use serde_json::json;

    #[test]
    fn normalizes_mysql_boolean_values_and_preserves_legacy_nulls() {
        let mut orders = vec![
            json!({"portfolio_entry_rejected": 0, "has_observed_spread": 1}),
            json!({"portfolio_entry_rejected": 1, "has_observed_spread": 0}),
            json!({"portfolio_entry_rejected": false, "has_observed_spread": null}),
        ];

        assert_eq!(normalize_order_booleans(&mut orders), Ok(()));
        assert_eq!(
            orders,
            vec![
                json!({"portfolio_entry_rejected": false, "has_observed_spread": true}),
                json!({"portfolio_entry_rejected": true, "has_observed_spread": false}),
                json!({"portfolio_entry_rejected": false, "has_observed_spread": null}),
            ]
        );
    }

    #[test]
    fn rejects_invalid_observed_spread_boolean_values() {
        let mut orders = vec![json!({
            "portfolio_entry_rejected": 0,
            "has_observed_spread": 2
        })];

        assert_eq!(
            normalize_order_booleans(&mut orders),
            Err(RepositoryError::IncompleteResult)
        );
    }
}
