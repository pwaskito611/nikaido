#![allow(clippy::expect_used)]

use super::{
    BacktestResultRepository, DECISION_INSERT_PREFIX, ORDER_HISTORY_INSERT_SQL,
    build_decision_insert_batch,
};
use crate::repo::error::RepositoryError;
use serde_json::{Value, json};
use sqlx::mysql::MySqlPoolOptions;

#[test]
fn decision_insert_prefix_lists_all_columns() {
    let columns = DECISION_INSERT_PREFIX
        .split_once('(')
        .expect("insert columns begin with an opening parenthesis")
        .1
        .split_once(')')
        .expect("insert columns end with a closing parenthesis")
        .0;

    assert_eq!(columns.split(',').count(), 43);
}

#[test]
fn decision_insert_batches_rows_with_all_bindings() {
    let decisions = [decision(), decision()];
    let query =
        build_decision_insert_batch(7, 0, &decisions).expect("valid decisions build a batch query");
    let sql = query.sql();
    let values = sql
        .split_once("VALUES")
        .expect("insert statement has a VALUES clause")
        .1;

    assert_eq!(values.matches('?').count(), 41 * decisions.len());
    assert_eq!(values.matches("?, ").count(), 41 * decisions.len());
    assert_eq!(
        values.matches("CURRENT_TIMESTAMP").count(),
        2 * decisions.len()
    );
    assert_eq!(
        values
            .matches("?, CURRENT_TIMESTAMP, CURRENT_TIMESTAMP)")
            .count(),
        decisions.len()
    );
    assert_eq!(values.matches("), (").count(), decisions.len() - 1);
}

#[test]
fn order_history_insert_has_matching_column_and_value_counts() {
    let (columns, values) = ORDER_HISTORY_INSERT_SQL
        .split_once("VALUES")
        .expect("order insert has a VALUES clause");
    let column_count = columns
        .split_once('(')
        .expect("order insert columns begin with an opening parenthesis")
        .1
        .split_once(')')
        .expect("order insert columns end with a closing parenthesis")
        .0
        .split(',')
        .count();
    let value_count = values
        .split_once('(')
        .expect("order insert values begin with an opening parenthesis")
        .1
        .split_once(')')
        .expect("order insert values end with a closing parenthesis")
        .0
        .split(',')
        .count();

    assert_eq!(column_count, value_count);
    assert_eq!(values.matches('?').count(), column_count - 2);
}

fn decision() -> Value {
    json!({
        "candle": {
            "id": 11,
            "pair_id": 12,
            "timeframe_type_id": 13,
            "price_date": "2026-01-02 03:04:05",
            "intrabar_phase": "open",
            "open": 1.0,
            "high": 2.0,
            "low": 0.5,
            "close": 1.5,
            "mid_low": 0.75,
            "midpoint": 1.25,
            "mid_high": 1.75,
            "source_high": 2.0,
            "source_low": 0.5,
            "bid_open": null,
            "bid_high": null,
            "bid_low": null,
            "bid_close": null,
            "bid_mid_low": null,
            "bid_midpoint": null,
            "bid_mid_high": null,
            "ask_open": null,
            "ask_high": null,
            "ask_low": null,
            "ask_close": null,
            "ask_mid_low": null,
            "ask_midpoint": null,
            "ask_mid_high": null,
            "volume": null,
            "volume_type": "unknown"
        },
        "result": false,
        "signal": "none",
        "quantity": null,
        "quantity_unit": "units",
        "stop_loss": null,
        "take_profit": null,
        "entry_order_status": "none",
        "entry_limit_price": null,
        "entry_rejection_reason": null
    })
}

#[test]
fn rejects_invalid_result_inputs_without_connecting_to_mysql() {
    let runtime = tokio::runtime::Runtime::new().expect("test runtime creation succeeds");
    let (zero_id, empty_payload) = runtime.block_on(async {
        let pool = MySqlPoolOptions::new()
            .connect_lazy("mysql://user:pass@127.0.0.1:3306/backtest")
            .expect("lazy MySQL pool creation succeeds");
        let repository = BacktestResultRepository::new(pool);
        (
            repository.record_success(0, b"{}").await,
            repository.record_success(1, b"").await,
        )
    });

    assert!(matches!(
        zero_id,
        Err(RepositoryError::InvalidQueryParameters(
            "pair-run ID and result payload"
        ))
    ));
    assert!(matches!(
        empty_payload,
        Err(RepositoryError::InvalidQueryParameters(
            "pair-run ID and result payload"
        ))
    ));
}
