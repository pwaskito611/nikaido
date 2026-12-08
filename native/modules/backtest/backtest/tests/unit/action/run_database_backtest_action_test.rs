#![allow(clippy::expect_used)]

use super::{
    BacktestRequest, DatabaseConfig, RuntimeInput, TradeCostComponentInput,
    TradeCostComponentsInput, TradeCostInput, WorkerRange, encode_uri_component, format_host,
    make_worker_config, runtime_config, validate_parallel_worker_count, validate_request,
};
use crate::action::run_database_backtest_action::{ActionError, BacktestOutcome};
use crate::domain::envelope_version::EnvelopeVersion;
use crate::kernel::config_input_parser::ConfigEnvelope;
use crate::kernel::memory_config::MemoryConfig;
use crate::kernel::request_context::{RequestContext, make_request_context};
use crate::repo::market_data_snapshot::{CashFlow, MarketDataSnapshot, Money, Price, Quantity};
use numerical::fixed_point::SCALE;

fn trade_cost_component() -> TradeCostComponentInput {
    TradeCostComponentInput {
        enabled: true,
        method: "per_order".to_string(),
        rate: 2.5,
        applies_to: "both".to_string(),
    }
}

fn request() -> BacktestRequest {
    BacktestRequest {
        market_pair_id: 1,
        timeframe_type_id: 2,
        pair_run_id: 3,
        base: "AAA".to_string(),
        quote: "BBB".to_string(),
        from: "2026-01-01 00:00:00".to_string(),
        to: "2026-01-02 00:00:00".to_string(),
        execution_config_json: "{}".to_string(),
        database: DatabaseConfig {
            host: "localhost".to_string(),
            username: "user".to_string(),
            password: "secret".to_string(),
            database: "market".to_string(),
            port: 3306,
        },
        runtime: RuntimeInput {
            from_micros: 1,
            to_micros: 2,
            cpu_process_count: 1,
            use_related_pairs: true,
            use_fundamentals: true,
            warmup_lookback: 200,
            manage_open_orders_until_micros: None,
            active_from_minute: 0,
            active_until_minute: 1439,
            excluded_weekdays_mask: 0,
            initial_capital: 1000.0,
            partial_fill_enabled: true,
            partial_fill_mode: "volume".to_string(),
            unfilled_order_policy: "cancel".to_string(),
            partial_fill_ratio: 0.5,
            max_participation_rate: 0.25,
            slippage_enabled: true,
            slippage_mode: "dynamic".to_string(),
            slippage_direction: "random".to_string(),
            slippage_distribution: "normal".to_string(),
            pip_size: 0.0001,
            fixed_slippage: 0.5,
            minimum_slippage: 0.0,
            maximum_slippage: 10.0,
            slippage_mean: 0.0,
            slippage_standard_deviation: 1.0,
            base_slippage: 0.25,
            volatility_factor: 0.5,
            volume_impact_factor: 0.25,
            spread_factor: 0.1,
            random_seed: 7,
            trade_costs: TradeCostInput {
                enabled: true,
                components: TradeCostComponentsInput {
                    commission: trade_cost_component(),
                    exchange_fee: trade_cost_component(),
                    clearing_fee: trade_cost_component(),
                    regulatory_fee: trade_cost_component(),
                    transaction_tax: trade_cost_component(),
                    borrow_fee: trade_cost_component(),
                    financing_fee: trade_cost_component(),
                },
            },
            include_cash_flows: true,
        },
        worker_output: false,
    }
}

fn snapshot(quantity_unit: &str, tick_size: i64) -> MarketDataSnapshot {
    MarketDataSnapshot {
        market_pair_id: 1,
        base: "AAA".to_string(),
        quote: "BBB".to_string(),
        timeframe_name: "test".to_string(),
        quantity_unit: quantity_unit.to_string(),
        contract_size: 50 * SCALE,
        tick_size: Price(tick_size),
        tick_value: Money(SCALE / 100),
        minimum_quantity: Quantity(1),
        quantity_step: Quantity(1),
        initial_margin_rate: 0,
        candles: Vec::new(),
        cash_flows: Vec::<CashFlow>::new(),
        strategy_cash_flows: Vec::new(),
        related_pairs: Vec::new(),
        fundamental_observations: Vec::new(),
        news_items: Vec::new(),
    }
}

#[test]
fn exposes_the_database_backtest_action_contract() {
    let _: fn(&mut RequestContext<'_>) -> Result<BacktestOutcome, ActionError> =
        super::run_database_backtest_action;
}

#[test]
fn rejects_a_malformed_payload_before_opening_database_connections() {
    let request = ConfigEnvelope {
        version: EnvelopeVersion::V1,
        execution_key: "unit-test".to_string(),
        payload: serde_json::Value::Null,
    };
    let mut context = make_request_context(&request, MemoryConfig { arena_capacity: 0 })
        .expect("zero-capacity request arena should be valid");

    let result = super::run_database_backtest_action(&mut context);

    assert!(matches!(
        result,
        Err(error)
            if error.kind() == "invalid_configuration"
                && error.exit_code() == 2
    ));
}

#[test]
fn validates_required_values_and_execution_json_before_connecting() {
    assert!(validate_request(&request()).is_ok());

    let mut invalid_pair = request();
    invalid_pair.market_pair_id = 0;
    let error = validate_request(&invalid_pair);
    assert!(matches!(
        error,
        Err(value) if value.kind() == "invalid_configuration"
    ));

    let mut invalid_execution_json = request();
    invalid_execution_json.execution_config_json = "{".to_string();
    assert!(validate_request(&invalid_execution_json).is_err());

    let mut excessive_workers = request();
    excessive_workers.runtime.cpu_process_count = 65;
    assert!(validate_request(&excessive_workers).is_err());
}

#[test]
fn worker_config_uses_its_range_and_disables_nested_workers_and_persistence() {
    let worker_range = WorkerRange {
        from: "2026-01-01 01:00:00".to_string(),
        to: "2026-01-01 02:00:00".to_string(),
        from_micros: 10,
        to_micros: 20,
        candle_count: 2,
    };
    let bytes = make_worker_config(&request(), &worker_range, "unit-worker")
        .expect("worker configuration serializes");
    let config: serde_json::Value =
        serde_json::from_slice(&bytes).expect("worker configuration is valid JSON");

    assert_eq!(
        config.get("execution_key"),
        Some(&serde_json::json!("unit-worker"))
    );
    assert_eq!(
        config.get("from"),
        Some(&serde_json::json!("2026-01-01 01:00:00"))
    );
    assert_eq!(
        config.get("to"),
        Some(&serde_json::json!("2026-01-02 00:00:00"))
    );
    assert_eq!(config.get("worker_output"), Some(&serde_json::json!(true)));
    assert_eq!(config.get("pair_run_id"), Some(&serde_json::json!(0)));
    let runtime = config.get("runtime").expect("runtime config exists");
    assert_eq!(runtime.get("from_micros"), Some(&serde_json::json!(10)));
    assert_eq!(runtime.get("to_micros"), Some(&serde_json::json!(20)));
    assert_eq!(
        runtime.get("manage_open_orders_until_micros"),
        Some(&serde_json::json!(2))
    );
    assert_eq!(
        runtime.get("cpu_process_count"),
        Some(&serde_json::json!(1))
    );
}

#[test]
fn requires_an_exact_worker_count_for_parallel_runs() {
    assert!(validate_parallel_worker_count(2, 2).is_ok());
    assert!(matches!(
        validate_parallel_worker_count(1, 2),
        Err(error) if error.kind() == "insufficient_parallel_work"
    ));
}

#[test]
fn derives_runtime_contract_and_execution_settings_from_request_and_snapshot() {
    let config = runtime_config(&request(), &snapshot("lot", SCALE / 4))
        .expect("valid contract metadata produces runtime configuration");

    assert_eq!(config.quantity_multiplier, 50 * SCALE);
    assert_eq!(config.pnl_per_price_unit, SCALE / 25);
    assert_eq!(config.initial_capital.to_f64(), 1000.0);
    assert_eq!(config.partial_fill_mode, super::PartialFillMode::Volume);
    assert!(config.cancel_unfilled_orders);
    assert_eq!(config.slippage.mode, super::SlippageMode::Dynamic);
    assert_eq!(config.slippage.direction, super::SlippageDirection::Random);
    assert_eq!(
        config.slippage.distribution,
        super::SlippageDistribution::Normal
    );
    assert!(config.trade_costs_enabled);
    assert!(config.include_cash_flows);
    assert!(matches!(
        config.trade_costs.first(),
        Some(setting) if setting.enabled && setting.method == 0 && setting.applies_to == 0
    ));
}

#[test]
fn encodes_database_url_components_and_ipv6_hosts() {
    assert_eq!(encode_uri_component("p@ss:/"), "p%40ss%3A%2F");
    assert_eq!(format_host("2001:db8::1"), "[2001:db8::1]");
    assert_eq!(format_host("db.example"), "db.example");
}
