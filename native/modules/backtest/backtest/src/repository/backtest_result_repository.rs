//! Bulk result persistence for the database backtest.
//! Uses transaction locks and idempotent completion handling.
//!
//! MySQL only: the parent `market_type_backtest_run` transition uses
//! MySQL-specific SQL (`CONVERT(X'...' USING utf8mb4)`), so this repository
//! holds a `MySqlPool` directly.

use serde_json::Value;
use sqlx::{MySql, QueryBuilder, Row, Transaction, mysql::MySqlPool};

use crate::repo::error::RepositoryError;

const DECISION_INSERT_PREFIX: &str = "INSERT INTO market_type_backtest_decision \
                 (pair_run_id, decision_index, candle_id, pair_id, timeframe_type_id, candle_at, \
                  intrabar_phase, result, `signal`, quantity, quantity_unit, stop_loss, take_profit, \
                  entry_order_status, entry_limit_price, entry_rejection_reason, open, high, low, \
                  close, mid_low, midpoint, mid_high, source_high, source_low, bid_open, bid_high, \
                  bid_low, bid_close, bid_mid_low, bid_midpoint, bid_mid_high, ask_open, ask_high, \
                  ask_low, ask_close, ask_mid_low, ask_midpoint, ask_mid_high, volume, volume_type, \
                  created_at, updated_at) VALUES ";
const ORDER_HISTORY_INSERT_SQL: &str = "INSERT INTO market_type_backtest_order_history \
                 (pair_run_id, order_key, `signal`, open_date, close_date, entry_price, \
                  entry_price_source, stop_loss, take_profit, close_reason, close_price, \
                  strategy_quantity, quantity_unit, quantity_multiplier, pnl_multiplier, \
                  risk_amount, requested_risk_amount, position_size, requested_position_size, \
                  remaining_entry_quantity, remaining_position_size, closed_position_size, \
                  cancelled_entry_quantity, cancelled_exit_quantity, realized_profit_loss, \
                  gross_realized_profit_loss, \
                  capital_at_open, profit_loss, capital_after_close, requested_initial_margin, \
                  entry_order_type, entry_status, exit_status, requested_entry_price, decision_date, \
                  portfolio_entry_rejected, \
                  portfolio_allocation_factor, portfolio_requested_risk_amount, \
                  portfolio_allocated_risk_amount, portfolio_rejection_reason, entry_spread, \
                  minimum_spread, maximum_spread, has_observed_spread, created_at, updated_at) \
                 VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, \
                         ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, \
                          ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, \
                          ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, \
                          CURRENT_TIMESTAMP, CURRENT_TIMESTAMP)";
const DECISION_BATCH_SIZE: usize = 500; // 20,500 parameters, below MySQL's limit.

/// Record a successful pair-run result and, when the parent run has all pairs
/// terminal, complete it. Idempotent: a repeat call for an already-succeeded
/// pair-run commits without touching the row.
pub struct BacktestResultRepository {
    pool: MySqlPool,
}

impl BacktestResultRepository {
    pub fn new(pool: MySqlPool) -> Self {
        Self { pool }
    }

    pub async fn record_success(
        &self,
        pair_run_id: u64,
        serialized_result: &[u8],
    ) -> Result<(), RepositoryError> {
        // Step: reject empty inputs before touching the transaction.
        if pair_run_id == 0 || serialized_result.is_empty() {
            return Err(RepositoryError::InvalidQueryParameters(
                "pair-run ID and result payload",
            ));
        }

        // Step: open the transaction. `Transaction` rolls back on drop, but we
        // roll back explicitly on the error path so the error the caller sees
        // is the one that caused the failure, not a rollback error.
        let mut tx = self.pool.begin().await?;

        match self
            .record_success_inner(&mut tx, pair_run_id, serialized_result)
            .await
        {
            Ok(()) => {
                tx.commit().await?;
                Ok(())
            }
            Err(err) => {
                // Best-effort rollback; the original error is what the caller
                // needs to see.
                let _ = tx.rollback().await;
                Err(err)
            }
        }
    }

    async fn record_success_inner(
        &self,
        tx: &mut Transaction<'_, MySql>,
        pair_run_id: u64,
        serialized_result: &[u8],
    ) -> Result<(), RepositoryError> {
        // Step: lock the pair-run row to serialize concurrent writes.
        let pair_run_row = sqlx::query(
            "SELECT id, run_id, status \
             FROM market_type_backtest_pair_run \
             WHERE id = ? FOR UPDATE",
        )
        .bind(pair_run_id)
        .fetch_optional(&mut **tx)
        .await?;
        let pair_run = pair_run_row.ok_or(RepositoryError::RecordNotFound("pair-run row"))?;
        let pair_run_status: String = pair_run.try_get("status")?;
        let run_id: u64 = pair_run.try_get("run_id")?;

        // Step: idempotency — a succeeded pair-run is terminal.
        if pair_run_status == "succeeded" {
            return Ok(());
        }
        // Step: only a running pair-run can be completed natively.
        if pair_run_status != "running" {
            return Err(RepositoryError::TransactionState(
                "only a running pair-run can be completed",
            ));
        }
        let mut result: Value = serde_json::from_slice(serialized_result)
            .map_err(|_| RepositoryError::InvalidResult("result JSON"))?;
        if !result.is_object() {
            return Err(RepositoryError::InvalidResult("result object"));
        }
        if let Some(decisions) = result.get_mut("results").and_then(Value::as_array_mut) {
            decisions
                .retain(|decision| decision.get("signal").and_then(Value::as_str) != Some("none"));
        }

        // Step: lock the parent run row.
        let run_row = sqlx::query(
            "SELECT id, total_pairs \
             FROM market_type_backtest_run \
             WHERE id = ? FOR UPDATE",
        )
        .bind(run_id)
        .fetch_optional(&mut **tx)
        .await?;
        let run = run_row.ok_or(RepositoryError::RecordNotFound("parent run row"))?;
        let total_pairs: u32 = run.try_get("total_pairs")?;

        // Step: persist normalized result records in the same transaction as
        // the pair-run status transition.
        self.persist_normalized_result(tx, pair_run_id, &result)
            .await?;

        let update_pair_sql = format!(
            "UPDATE market_type_backtest_pair_run \
             SET status = 'succeeded', failure_message = NULL, \
                 completed_at = CURRENT_TIMESTAMP, \
                 updated_at = CURRENT_TIMESTAMP \
             WHERE id = {pair_run_id} AND status = 'running'"
        );
        let affected = sqlx::query(&update_pair_sql)
            .execute(&mut **tx)
            .await?
            .rows_affected();
        if affected != 1 {
            return Err(RepositoryError::TransactionState(
                "pair-run changed state before its result was written",
            ));
        }

        // Step: count terminal + failed pair-runs for the parent run.
        let counts_row = sqlx::query(
            "SELECT \
                 COUNT(CASE WHEN status IN ('succeeded', 'failed') THEN 1 END) AS terminal, \
                 COUNT(CASE WHEN status = 'failed' THEN 1 END) AS failed \
             FROM market_type_backtest_pair_run \
             WHERE run_id = ?",
        )
        .bind(run_id)
        .fetch_one(&mut **tx)
        .await?;
        let terminal: i64 = counts_row.try_get("terminal")?;
        let failed: i64 = counts_row.try_get("failed")?;

        // Step: complete the parent run only after every expected pair-run is
        // terminal.
        if total_pairs > 0 && terminal >= i64::from(total_pairs) {
            let run_status = if failed > 0 {
                "completed_with_failures"
            } else {
                "completed"
            };
            let update_run_sql = format!(
                "UPDATE market_type_backtest_run \
                 SET status = '{run_status}', \
                     completed_at = CURRENT_TIMESTAMP, \
                     updated_at = CURRENT_TIMESTAMP \
                 WHERE id = {run_id} AND status = 'running'"
            );
            sqlx::query(&update_run_sql).execute(&mut **tx).await?;
        }

        Ok(())
    }

    async fn persist_normalized_result(
        &self,
        tx: &mut Transaction<'_, MySql>,
        pair_run_id: u64,
        result: &Value,
    ) -> Result<(), RepositoryError> {
        let initial_capital = required_number(result, "initial_capital")?;
        let ending_capital = required_number(result, "ending_capital")?;
        let gross_realized_profit_loss = required_number(result, "gross_realized_profit_loss")?;
        let realized_profit_loss = required_number(result, "realized_profit_loss")?;
        let total_trade_costs = required_number(result, "total_trade_costs")?;
        let cash_flow_total = required_number(result, "cash_flow_total")?;
        let timeframe = required_text(result, "timeframe")?;
        let result_from = required_text(result, "from")?;
        let result_to = required_text(result, "to")?;
        let quantity_unit = required_text(result, "quantity_unit")?;
        let units_per_lot = required_number(result, "units_per_lot")?;
        let quantity_multiplier = required_number(result, "quantity_multiplier")?;
        let evaluated_candle_count = required_integer(result, "evaluated_candle_count")?;

        sqlx::query(
            "INSERT INTO market_type_backtest_pair_summary \
             (pair_run_id, initial_capital, ending_capital, gross_realized_profit_loss, \
              realized_profit_loss, total_trade_costs, cash_flow_total, timeframe, \
              result_from, result_to, quantity_unit, units_per_lot, quantity_multiplier, \
              evaluated_candle_count, \
              created_at, updated_at) \
             VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, CURRENT_TIMESTAMP, CURRENT_TIMESTAMP)",
        )
        .bind(pair_run_id)
        .bind(initial_capital)
        .bind(ending_capital)
        .bind(gross_realized_profit_loss)
        .bind(realized_profit_loss)
        .bind(total_trade_costs)
        .bind(cash_flow_total)
        .bind(timeframe)
        .bind(result_from)
        .bind(result_to)
        .bind(quantity_unit)
        .bind(units_per_lot)
        .bind(quantity_multiplier)
        .bind(evaluated_candle_count)
        .execute(&mut **tx)
        .await?;

        self.persist_orders(tx, pair_run_id, result.get("order_history"))
            .await?;
        self.persist_decisions(tx, pair_run_id, result.get("results"))
            .await?;
        self.persist_cash_flows(tx, pair_run_id, result.get("cash_flows"))
            .await?;

        Ok(())
    }

    async fn persist_orders(
        &self,
        tx: &mut Transaction<'_, MySql>,
        pair_run_id: u64,
        orders: Option<&Value>,
    ) -> Result<(), RepositoryError> {
        let orders = required_array(orders, "order_history")?;
        for order in orders {
            let order_key = required_integer(order, "id")?;
            let order_id = sqlx::query(ORDER_HISTORY_INSERT_SQL)
                .bind(pair_run_id)
                .bind(order_key)
                .bind(required_text(order, "signal")?)
                .bind(required_text(order, "open_date")?)
                .bind(optional_text(order, "close_date")?)
                .bind(required_number(order, "entry_price")?)
                .bind(required_text(order, "entry_price_source")?)
                .bind(optional_number(order, "stop_loss")?)
                .bind(optional_number(order, "take_profit")?)
                .bind(optional_text(order, "close_reason")?)
                .bind(optional_number(order, "close_price")?)
                .bind(required_number(order, "strategy_quantity")?)
                .bind(required_text(order, "quantity_unit")?)
                .bind(required_number(order, "quantity_multiplier")?)
                .bind(required_number(order, "pnl_multiplier")?)
                .bind(required_number(order, "risk_amount")?)
                .bind(required_number(order, "requested_risk_amount")?)
                .bind(required_number(order, "position_size")?)
                .bind(required_number(order, "requested_position_size")?)
                .bind(required_number(order, "remaining_entry_quantity")?)
                .bind(required_number(order, "remaining_position_size")?)
                .bind(required_number(order, "closed_position_size")?)
                .bind(required_number(order, "cancelled_entry_quantity")?)
                .bind(required_number(order, "cancelled_exit_quantity")?)
                .bind(required_number(order, "realized_profit_loss")?)
                .bind(optional_number(order, "gross_realized_profit_loss")?)
                .bind(required_number(order, "capital_at_open")?)
                .bind(optional_number(order, "profit_loss")?)
                .bind(optional_number(order, "capital_after_close")?)
                .bind(optional_number(order, "requested_initial_margin")?)
                .bind(optional_text(order, "entry_order_type")?)
                .bind(optional_text(order, "entry_status")?)
                .bind(optional_text(order, "exit_status")?)
                .bind(optional_number(order, "requested_entry_price")?)
                .bind(optional_text(order, "decision_date")?)
                .bind(optional_boolean(order, "portfolio_entry_rejected")?.unwrap_or(false))
                .bind(optional_number(order, "portfolio_allocation_factor")?)
                .bind(optional_number(order, "portfolio_requested_risk_amount")?)
                .bind(optional_number(order, "portfolio_allocated_risk_amount")?)
                .bind(optional_text(order, "portfolio_rejection_reason")?)
                .bind(optional_number(order, "entry_spread")?)
                .bind(optional_number(order, "minimum_spread")?)
                .bind(optional_number(order, "maximum_spread")?)
                .bind(optional_boolean(order, "has_observed_spread")?)
                .execute(&mut **tx)
                .await?
                .last_insert_id();

            self.persist_order_observations(tx, order_id, order).await?;
            self.persist_fills(tx, order_id, "entry", order.get("entry_fills"))
                .await?;
            self.persist_fills(tx, order_id, "exit", order.get("exit_fills"))
                .await?;
            self.persist_trade_costs(tx, order_id, None, order.get("trade_costs"))
                .await?;
        }

        Ok(())
    }

    async fn persist_order_observations(
        &self,
        tx: &mut Transaction<'_, MySql>,
        order_id: u64,
        order: &Value,
    ) -> Result<(), RepositoryError> {
        for (observation_type, field) in [
            ("closest_to_stop_loss", "closest_to_stop_loss"),
            ("closest_to_take_profit", "closest_to_take_profit"),
            ("adverse_extreme", "adverse_extreme"),
            ("favorable_extreme", "favorable_extreme"),
        ] {
            let Some(observation) = order.get(field).filter(|value| !value.is_null()) else {
                continue;
            };
            if !observation.is_object() {
                return Err(RepositoryError::InvalidResult(field));
            }
            sqlx::query(
                "INSERT INTO market_type_backtest_order_observation \
                 (order_history_id, observation_type, price, observed_at, source, distance, \
                  created_at, updated_at) \
                 VALUES (?, ?, ?, ?, ?, ?, CURRENT_TIMESTAMP, CURRENT_TIMESTAMP)",
            )
            .bind(order_id)
            .bind(observation_type)
            .bind(required_number(observation, "price")?)
            .bind(required_text(observation, "date")?)
            .bind(required_text(observation, "source")?)
            .bind(optional_number(observation, "distance")?)
            .execute(&mut **tx)
            .await?;
        }

        Ok(())
    }

    async fn persist_fills(
        &self,
        tx: &mut Transaction<'_, MySql>,
        order_id: u64,
        side: &str,
        fills: Option<&Value>,
    ) -> Result<(), RepositoryError> {
        let fills = required_array(fills, "order fills")?;
        for (fill_index, fill) in fills.iter().enumerate() {
            let fill_index = u32::try_from(fill_index)
                .map_err(|_| RepositoryError::NumericOverflow("fill index"))?;
            let fill_id = sqlx::query(
                "INSERT INTO market_type_backtest_order_fill \
                 (order_history_id, side, fill_index, quantity, price, filled_at, source, \
                  requested_quantity, remaining_quantity, fill_ratio, status, gross_profit_loss, \
                  profit_loss, capital_after, reason, created_at, updated_at) \
                 VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, CURRENT_TIMESTAMP, CURRENT_TIMESTAMP)",
            )
            .bind(order_id)
            .bind(side)
            .bind(fill_index)
            .bind(required_number(fill, "quantity")?)
            .bind(required_number(fill, "price")?)
            .bind(required_text(fill, "date")?)
            .bind(required_text(fill, "source")?)
            .bind(required_number(fill, "requested_quantity")?)
            .bind(required_number(fill, "remaining_quantity")?)
            .bind(required_number(fill, "fill_ratio")?)
            .bind(required_text(fill, "status")?)
            .bind(optional_number(fill, "gross_profit_loss")?)
            .bind(optional_number(fill, "profit_loss")?)
            .bind(optional_number(fill, "capital_after")?)
            .bind(optional_text(fill, "reason")?)
            .execute(&mut **tx)
            .await?
            .last_insert_id();

            self.persist_trade_costs(tx, order_id, Some(fill_id), fill.get("trade_costs"))
                .await?;
        }

        Ok(())
    }

    async fn persist_trade_costs(
        &self,
        tx: &mut Transaction<'_, MySql>,
        order_id: u64,
        fill_id: Option<u64>,
        costs: Option<&Value>,
    ) -> Result<(), RepositoryError> {
        let Some(costs) = costs.and_then(Value::as_object) else {
            return Ok(());
        };
        for (component, amount) in costs {
            let amount = amount
                .as_f64()
                .filter(|value| value.is_finite())
                .ok_or(RepositoryError::InvalidResult("trade cost amount"))?;
            sqlx::query(
                "INSERT INTO market_type_backtest_trade_cost \
                 (order_history_id, order_fill_id, component, amount, created_at, updated_at) \
                 VALUES (?, ?, ?, ?, CURRENT_TIMESTAMP, CURRENT_TIMESTAMP)",
            )
            .bind(order_id)
            .bind(fill_id)
            .bind(component)
            .bind(amount)
            .execute(&mut **tx)
            .await?;
        }

        Ok(())
    }

    async fn persist_decisions(
        &self,
        tx: &mut Transaction<'_, MySql>,
        pair_run_id: u64,
        decisions: Option<&Value>,
    ) -> Result<(), RepositoryError> {
        let decisions = required_array(decisions, "results")?;
        for (batch_index, batch) in decisions.chunks(DECISION_BATCH_SIZE).enumerate() {
            let first_decision_index = batch_index
                .checked_mul(DECISION_BATCH_SIZE)
                .ok_or(RepositoryError::NumericOverflow("decision index"))?;
            let mut query = build_decision_insert_batch(pair_run_id, first_decision_index, batch)?;
            query.build().execute(&mut **tx).await?;
        }

        Ok(())
    }

    async fn persist_cash_flows(
        &self,
        tx: &mut Transaction<'_, MySql>,
        pair_run_id: u64,
        cash_flows: Option<&Value>,
    ) -> Result<(), RepositoryError> {
        let Some(cash_flows) = cash_flows else {
            return Ok(());
        };
        let cash_flows = cash_flows
            .as_array()
            .ok_or(RepositoryError::InvalidResult("cash_flows array"))?;
        for flow in cash_flows {
            sqlx::query(
                "INSERT INTO market_type_backtest_cash_flow \
                 (pair_run_id, event_id, order_key, event_type, ex_date, recognized_at, \
                  quantity, amount_per_unit, amount, created_at, updated_at) \
                 VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, CURRENT_TIMESTAMP, CURRENT_TIMESTAMP)",
            )
            .bind(pair_run_id)
            .bind(required_integer(flow, "event_id")?)
            .bind(required_integer(flow, "order_id")?)
            .bind(required_text(flow, "event_type")?)
            .bind(optional_text(flow, "ex_date")?)
            .bind(required_text(flow, "recognized_at")?)
            .bind(required_number(flow, "quantity")?)
            .bind(required_number(flow, "amount_per_unit")?)
            .bind(required_number(flow, "amount")?)
            .execute(&mut **tx)
            .await?;
        }

        Ok(())
    }
}

fn build_decision_insert_batch<'a>(
    pair_run_id: u64,
    first_decision_index: usize,
    decisions: &'a [Value],
) -> Result<QueryBuilder<'a, MySql>, RepositoryError> {
    let mut query = QueryBuilder::new(DECISION_INSERT_PREFIX);
    for (offset, decision) in decisions.iter().enumerate() {
        if offset > 0 {
            query.push(", ");
        }
        let decision_index = first_decision_index
            .checked_add(offset)
            .and_then(|index| u32::try_from(index).ok())
            .ok_or(RepositoryError::NumericOverflow("decision index"))?;
        let candle = decision
            .get("candle")
            .filter(|value| value.is_object())
            .ok_or(RepositoryError::InvalidResult("decision candle"))?;

        query.push("(");
        {
            let mut values = query.separated(", ");
            values.push_bind(pair_run_id);
            values.push_bind(decision_index);
            values.push_bind(required_integer(candle, "id")?);
            values.push_bind(required_integer(candle, "pair_id")?);
            values.push_bind(required_integer(candle, "timeframe_type_id")?);
            values.push_bind(required_text(candle, "price_date")?);
            values.push_bind(required_text(candle, "intrabar_phase")?);
            values.push_bind(required_boolean(decision, "result")?);
            values.push_bind(required_text(decision, "signal")?);
            values.push_bind(optional_number(decision, "quantity")?);
            values.push_bind(required_text(decision, "quantity_unit")?);
            values.push_bind(optional_number(decision, "stop_loss")?);
            values.push_bind(optional_number(decision, "take_profit")?);
            values.push_bind(required_text(decision, "entry_order_status")?);
            values.push_bind(optional_number(decision, "entry_limit_price")?);
            values.push_bind(optional_text(decision, "entry_rejection_reason")?);
            values.push_bind(required_number(candle, "open")?);
            values.push_bind(required_number(candle, "high")?);
            values.push_bind(required_number(candle, "low")?);
            values.push_bind(required_number(candle, "close")?);
            values.push_bind(required_number(candle, "mid_low")?);
            values.push_bind(required_number(candle, "midpoint")?);
            values.push_bind(required_number(candle, "mid_high")?);
            values.push_bind(required_number(candle, "source_high")?);
            values.push_bind(required_number(candle, "source_low")?);
            values.push_bind(optional_number(candle, "bid_open")?);
            values.push_bind(optional_number(candle, "bid_high")?);
            values.push_bind(optional_number(candle, "bid_low")?);
            values.push_bind(optional_number(candle, "bid_close")?);
            values.push_bind(optional_number(candle, "bid_mid_low")?);
            values.push_bind(optional_number(candle, "bid_midpoint")?);
            values.push_bind(optional_number(candle, "bid_mid_high")?);
            values.push_bind(optional_number(candle, "ask_open")?);
            values.push_bind(optional_number(candle, "ask_high")?);
            values.push_bind(optional_number(candle, "ask_low")?);
            values.push_bind(optional_number(candle, "ask_close")?);
            values.push_bind(optional_number(candle, "ask_mid_low")?);
            values.push_bind(optional_number(candle, "ask_midpoint")?);
            values.push_bind(optional_number(candle, "ask_mid_high")?);
            values.push_bind(optional_number(candle, "volume")?);
            values.push_bind(required_text(candle, "volume_type")?);
            values.push("CURRENT_TIMESTAMP");
            values.push("CURRENT_TIMESTAMP");
        }
        query.push(")");
    }

    Ok(query)
}

fn required_array<'a>(
    value: Option<&'a Value>,
    field: &'static str,
) -> Result<&'a [Value], RepositoryError> {
    value
        .and_then(Value::as_array)
        .map(Vec::as_slice)
        .ok_or(RepositoryError::InvalidResult(field))
}

fn required_text<'a>(value: &'a Value, field: &'static str) -> Result<&'a str, RepositoryError> {
    value
        .get(field)
        .and_then(Value::as_str)
        .filter(|text| !text.is_empty())
        .ok_or(RepositoryError::InvalidResult(field))
}

fn optional_text<'a>(
    value: &'a Value,
    field: &'static str,
) -> Result<Option<&'a str>, RepositoryError> {
    match value.get(field) {
        None | Some(Value::Null) => Ok(None),
        Some(Value::String(text)) => Ok(Some(text)),
        _ => Err(RepositoryError::InvalidResult(field)),
    }
}

fn required_number(value: &Value, field: &'static str) -> Result<f64, RepositoryError> {
    value
        .get(field)
        .and_then(Value::as_f64)
        .filter(|number| number.is_finite())
        .ok_or(RepositoryError::InvalidResult(field))
}

fn optional_number(value: &Value, field: &'static str) -> Result<Option<f64>, RepositoryError> {
    match value.get(field) {
        None | Some(Value::Null) => Ok(None),
        Some(value) => value
            .as_f64()
            .filter(|number| number.is_finite())
            .map(Some)
            .ok_or(RepositoryError::InvalidResult(field)),
    }
}

fn required_integer(value: &Value, field: &'static str) -> Result<u64, RepositoryError> {
    value
        .get(field)
        .and_then(Value::as_u64)
        .ok_or(RepositoryError::InvalidResult(field))
}

fn required_boolean(value: &Value, field: &'static str) -> Result<bool, RepositoryError> {
    value
        .get(field)
        .and_then(Value::as_bool)
        .ok_or(RepositoryError::InvalidResult(field))
}

fn optional_boolean(value: &Value, field: &'static str) -> Result<Option<bool>, RepositoryError> {
    match value.get(field) {
        None | Some(Value::Null) => Ok(None),
        Some(value) => value
            .as_bool()
            .map(Some)
            .ok_or(RepositoryError::InvalidResult(field)),
    }
}

#[cfg(test)]
#[path = "../../tests/unit/repository/backtest_result_repository_test.rs"]
mod tests;
