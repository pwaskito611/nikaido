use serde::{Deserialize, Serialize};
use sqlx::any::{AnyConnectOptions, AnyPoolOptions};
use sqlx::mysql::{MySqlConnectOptions, MySqlPoolOptions};
use sqlx::{AnyPool, MySqlPool};
use std::io::Write;
use std::process::{Child, Command, Stdio};
use std::str::FromStr;

use crate::kernel::cpu_reservation::{CpuReservation, CpuReservationError};
use crate::kernel::request_context::RequestContext;
use crate::process::backtest_result_serializer::{SerializerError, serialize_backtest_result};
use crate::process::parallel_backtest::{
    MergeError, WorkerRange, merge_worker_results, split_worker_ranges,
};
use crate::process::run_backtest_runtime::{
    BacktestRuntimeConfig, BacktestRuntimeResult, PartialFillMode, RuntimeError, SlippageConfig,
    SlippageDirection, SlippageDistribution, SlippageMode, TradeCostSetting, run_backtest_runtime,
};
use crate::process::strategy::StrategyError;
use crate::repo::backtest_data_repository::{BacktestDataQuery, BacktestDataRepository};
use crate::repo::backtest_result_repository::BacktestResultRepository;
use crate::repo::error::RepositoryError;
use crate::repo::market_data_snapshot::MarketDataSnapshot;

const MAX_CPU_PROCESS_COUNT: usize = 64;

#[derive(Deserialize, Serialize)]
struct BacktestRequest {
    market_pair_id: u64,
    timeframe_type_id: u64,
    pair_run_id: u64,
    base: String,
    quote: String,
    from: String,
    to: String,
    execution_config_json: String,
    database: DatabaseConfig,
    runtime: RuntimeInput,
    #[serde(default)]
    worker_output: bool,
}

#[derive(Deserialize, Serialize)]
struct DatabaseConfig {
    host: String,
    username: String,
    password: String,
    database: String,
    port: u16,
}

#[derive(Deserialize, Serialize)]
struct RuntimeInput {
    from_micros: i64,
    to_micros: i64,
    #[serde(default = "default_cpu_process_count")]
    cpu_process_count: usize,
    #[serde(default = "default_include_related_pairs")]
    use_related_pairs: bool,
    #[serde(default = "default_include_fundamentals")]
    use_fundamentals: bool,
    #[serde(default = "default_warmup_lookback")]
    warmup_lookback: usize,
    #[serde(default)]
    manage_open_orders_until_micros: Option<i64>,
    active_from_minute: i32,
    active_until_minute: i32,
    excluded_weekdays_mask: u8,
    initial_capital: f64,
    partial_fill_enabled: bool,
    partial_fill_mode: String,
    unfilled_order_policy: String,
    partial_fill_ratio: f64,
    max_participation_rate: f64,
    slippage_enabled: bool,
    slippage_mode: String,
    slippage_direction: String,
    slippage_distribution: String,
    pip_size: f64,
    fixed_slippage: f64,
    minimum_slippage: f64,
    maximum_slippage: f64,
    slippage_mean: f64,
    slippage_standard_deviation: f64,
    base_slippage: f64,
    volatility_factor: f64,
    volume_impact_factor: f64,
    spread_factor: f64,
    random_seed: u32,
    trade_costs: TradeCostInput,
    include_cash_flows: bool,
}

#[derive(Deserialize, Serialize)]
struct TradeCostInput {
    enabled: bool,
    components: TradeCostComponentsInput,
}

#[derive(Deserialize, Serialize)]
struct TradeCostComponentsInput {
    commission: TradeCostComponentInput,
    exchange_fee: TradeCostComponentInput,
    clearing_fee: TradeCostComponentInput,
    regulatory_fee: TradeCostComponentInput,
    transaction_tax: TradeCostComponentInput,
    borrow_fee: TradeCostComponentInput,
    financing_fee: TradeCostComponentInput,
}

#[derive(Deserialize, Serialize)]
struct TradeCostComponentInput {
    enabled: bool,
    method: String,
    rate: f64,
    applies_to: String,
}

#[derive(Debug)]
pub struct ActionError {
    code: &'static str,
    message: &'static str,
    exit_code: u8,
}

impl ActionError {
    pub fn kind(&self) -> &'static str {
        self.code
    }

    pub fn message(&self) -> &'static str {
        self.message
    }

    pub fn exit_code(&self) -> u8 {
        self.exit_code
    }
}

pub struct BacktestOutcome {
    pub result: serde_json::Value,
}

/// Validate the request, load one bulk snapshot, run the strategy, and persist pair runs.
pub fn run_database_backtest_action(
    context: &mut RequestContext<'_>,
) -> Result<BacktestOutcome, ActionError> {
    // ── Phase 1: VALIDATE ──
    let request: BacktestRequest =
        serde_json::from_value(context.payload().clone()).map_err(|_| {
            error(
                "invalid_configuration",
                "The backtest configuration is invalid.",
                2,
            )
        })?;
    validate_request(&request)?;

    let cpu_reservation = if !request.worker_output && request.runtime.cpu_process_count > 1 {
        Some(
            CpuReservation::acquire(request.runtime.cpu_process_count)
                .map_err(map_cpu_reservation_error)?,
        )
    } else {
        None
    };

    // ── Phase 2: LOAD ──
    let runtime = tokio::runtime::Runtime::new()
        .map_err(|_| error("internal_error", "The backtest runtime could not start.", 1))?;
    let (snapshot, any_pool, mysql_pool) = runtime.block_on(async {
        let (any_pool, mysql_pool) = connect_database(&request.database).await?;
        let repository = BacktestDataRepository::new(any_pool.clone());
        let snapshot = repository
            .load(BacktestDataQuery {
                market_pair_id: request.market_pair_id,
                timeframe_type_id: request.timeframe_type_id,
                from: &request.from,
                to: &request.to,
                include_cash_flows: request.runtime.include_cash_flows,
                use_related_pairs: request.runtime.use_related_pairs,
                use_fundamentals: request.runtime.use_fundamentals,
                warmup_lookback: request.runtime.warmup_lookback,
            })
            .await
            .map_err(|error_value| map_repository_error("market-data query", error_value))?;
        Ok::<_, ActionError>((snapshot, any_pool, mysql_pool))
    })?;

    // ── Phase 3: TRANSFORM ──
    let config = runtime_config(&request, &snapshot)?;
    // ── Phase 4: EXECUTE ──
    let result = if request.worker_output || request.runtime.cpu_process_count <= 1 {
        run_backtest_runtime(&snapshot, &config, request.timeframe_type_id)
            .map_err(map_runtime_error)?
    } else {
        let ranges = split_worker_ranges(
            &snapshot,
            &request.from,
            &request.to,
            request.runtime.cpu_process_count,
        )
        .map_err(map_merge_error)?;
        validate_parallel_worker_count(ranges.len(), request.runtime.cpu_process_count)?;
        let workers = ranges
            .into_iter()
            .enumerate()
            .map(|(index, range)| {
                let worker_key = format!("{}-worker-{}", context.execution_key(), index + 1);
                let worker_cpu_id = cpu_reservation
                    .as_ref()
                    .and_then(|reservation| reservation.worker_cpu_id(index))
                    .ok_or_else(|| {
                        error(
                            "cpu_reservation_unavailable",
                            "An exclusive CPU could not be assigned to every worker.",
                            2,
                        )
                    })?;
                let worker_config = make_worker_config(&request, &range, &worker_key)?;
                Ok::<_, ActionError>((range, worker_config, worker_key, worker_cpu_id))
            })
            .collect::<Result<Vec<_>, _>>()?;
        let worker_results = std::thread::scope(|scope| {
            let handles = workers
                .into_iter()
                .map(|(range, worker_config, worker_key, worker_cpu_id)| {
                    scope.spawn(move || {
                        run_worker(&worker_config, &worker_key, worker_cpu_id)
                            .map(|result| (range, result))
                    })
                })
                .collect::<Vec<_>>();
            handles
                .into_iter()
                .map(|handle| {
                    handle
                        .join()
                        .map_err(|_| error("worker_failure", "A backtest worker failed.", 1))?
                })
                .collect::<Result<Vec<_>, ActionError>>()
        })?;
        merge_worker_results(worker_results, config.initial_capital.to_f64())
            .map_err(map_merge_error)?
    };
    if request.worker_output {
        return Ok(BacktestOutcome {
            result: serde_json::to_value(result).map_err(|_| {
                error(
                    "serialization_failure",
                    "The worker result could not be serialized.",
                    1,
                )
            })?,
        });
    }
    let payload = serialize_backtest_result(
        &snapshot,
        &request.from,
        &request.to,
        &request.execution_config_json,
        &result,
    )
    .map_err(map_serializer_error)?;

    // ── Phase 5: OUTPUT ──
    let serialized = serde_json::to_vec(&payload).map_err(|_| {
        error(
            "serialization_failure",
            "The backtest result could not be serialized.",
            1,
        )
    })?;
    if request.pair_run_id > 0 {
        runtime.block_on(async {
            BacktestResultRepository::new(mysql_pool)
                .record_success(request.pair_run_id, &serialized)
                .await
                .map_err(|error_value| map_repository_error("result persistence", error_value))
        })?;
    }
    drop(any_pool);
    Ok(BacktestOutcome { result: payload })
}

fn validate_request(request: &BacktestRequest) -> Result<(), ActionError> {
    // Validate identifiers and the date window before opening database connections.
    if request.market_pair_id == 0
        || request.timeframe_type_id == 0
        || request.from.is_empty()
        || request.to.is_empty()
        || request.from > request.to
        || request.base.trim().is_empty()
        || request.quote.trim().is_empty()
        || request.database.host.trim().is_empty()
        || request.database.username.trim().is_empty()
        || request.database.database.trim().is_empty()
        || request.database.port == 0
        || request.runtime.excluded_weekdays_mask > 0b0111_1111
        || request.runtime.cpu_process_count == 0
        || request.runtime.cpu_process_count > MAX_CPU_PROCESS_COUNT
        || request.runtime.warmup_lookback > 100_000
        || request
            .runtime
            .manage_open_orders_until_micros
            .is_some_and(|until| until < request.runtime.to_micros)
    {
        return Err(error(
            "invalid_configuration",
            "The backtest configuration contains invalid required values.",
            2,
        ));
    }
    serde_json::from_str::<serde_json::Value>(&request.execution_config_json).map_err(|_| {
        error(
            "invalid_configuration",
            "The execution configuration is invalid.",
            2,
        )
    })?;
    Ok(())
}

async fn connect_database(config: &DatabaseConfig) -> Result<(AnyPool, MySqlPool), ActionError> {
    // SQLx's Any driver permits repository tests to use SQLite while production connects to MySQL.
    sqlx::any::install_default_drivers();
    let mysql_options = MySqlConnectOptions::from_str("mysql://localhost")
        .map_err(|_| {
            error(
                "invalid_configuration",
                "The database configuration is invalid.",
                2,
            )
        })?
        .host(&config.host)
        .port(config.port)
        .username(&config.username)
        .password(&config.password)
        .database(&config.database);
    let connection_url = format!(
        "mysql://{}:{}@{}:{}/{}",
        encode_uri_component(&config.username),
        encode_uri_component(&config.password),
        format_host(&config.host),
        config.port,
        encode_uri_component(&config.database),
    );
    let any_options = AnyConnectOptions::from_str(&connection_url).map_err(|_| {
        error(
            "invalid_configuration",
            "The database configuration is invalid.",
            2,
        )
    })?;
    let any_pool = AnyPoolOptions::new()
        .max_connections(1)
        .connect_with(any_options)
        .await
        .map_err(|database_error| database_failure("connection", database_error))?;
    let mysql_pool = MySqlPoolOptions::new()
        .max_connections(1)
        .connect_with(mysql_options)
        .await
        .map_err(|database_error| database_failure("connection", database_error))?;
    Ok((any_pool, mysql_pool))
}

fn runtime_config(
    request: &BacktestRequest,
    snapshot: &MarketDataSnapshot,
) -> Result<BacktestRuntimeConfig, ActionError> {
    // Derive quantity and P/L multipliers from persisted contract metadata.
    let quantity_multiplier = if snapshot.quantity_unit == "units" {
        numerical::fixed_point::SCALE
    } else {
        snapshot.contract_size
    };
    let tick_size = snapshot.tick_size.0;
    if tick_size <= 0 {
        return Err(error(
            "invalid_contract",
            "The contract tick size must be positive.",
            2,
        ));
    }
    let pnl_per_price_unit = i64::try_from(
        i128::from(snapshot.tick_value.0)
            .checked_mul(i128::from(numerical::fixed_point::SCALE))
            .ok_or_else(|| error("overflow", "The contract multiplier overflowed.", 2))?
            / i128::from(tick_size),
    )
    .map_err(|_| error("overflow", "The contract multiplier overflowed.", 2))?;
    let initial_capital = numerical::fixed_point::Money::from_f64(request.runtime.initial_capital)
        .map_err(|_| {
            error(
                "invalid_configuration",
                "Initial capital must be finite and positive.",
                2,
            )
        })?;
    let partial_fill_mode = match request.runtime.partial_fill_mode.as_str() {
        "fixed" => PartialFillMode::Fixed,
        "volume" => PartialFillMode::Volume,
        _ => {
            return Err(error(
                "invalid_configuration",
                "The partial-fill mode is invalid.",
                2,
            ));
        }
    };
    let cancel_unfilled_orders = match request.runtime.unfilled_order_policy.as_str() {
        "keep" => false,
        "cancel" => true,
        _ => {
            return Err(error(
                "invalid_configuration",
                "The unfilled-order policy is invalid.",
                2,
            ));
        }
    };
    let slippage_mode = match request.runtime.slippage_mode.as_str() {
        "fixed" => SlippageMode::Fixed,
        "dynamic" => SlippageMode::Dynamic,
        "random" => SlippageMode::Random,
        _ => {
            return Err(error(
                "invalid_configuration",
                "The slippage mode is invalid.",
                2,
            ));
        }
    };
    let slippage_direction = match request.runtime.slippage_direction.as_str() {
        "adverse_only" => SlippageDirection::AdverseOnly,
        "random" => SlippageDirection::Random,
        _ => {
            return Err(error(
                "invalid_configuration",
                "The slippage direction is invalid.",
                2,
            ));
        }
    };
    let slippage_distribution = match request.runtime.slippage_distribution.as_str() {
        "uniform" => SlippageDistribution::Uniform,
        "normal" => SlippageDistribution::Normal,
        _ => {
            return Err(error(
                "invalid_configuration",
                "The slippage distribution is invalid.",
                2,
            ));
        }
    };
    let trade_costs = [
        &request.runtime.trade_costs.components.commission,
        &request.runtime.trade_costs.components.exchange_fee,
        &request.runtime.trade_costs.components.clearing_fee,
        &request.runtime.trade_costs.components.regulatory_fee,
        &request.runtime.trade_costs.components.transaction_tax,
        &request.runtime.trade_costs.components.borrow_fee,
        &request.runtime.trade_costs.components.financing_fee,
    ]
    .into_iter()
    .map(|component| {
        let method = match component.method.as_str() {
            "per_order" => 0,
            "transaction_value_percent" => 1,
            "per_quantity" => 2,
            "daily_notional_percent" => 3,
            _ => {
                return Err(error(
                    "invalid_configuration",
                    "A trade-cost method is invalid.",
                    2,
                ));
            }
        };
        let applies_to = match component.applies_to.as_str() {
            "both" => 0,
            "entry" => 1,
            "exit" => 2,
            _ => {
                return Err(error(
                    "invalid_configuration",
                    "A trade-cost side is invalid.",
                    2,
                ));
            }
        };
        Ok(TradeCostSetting {
            enabled: component.enabled,
            method,
            rate: component.rate,
            applies_to,
        })
    })
    .collect::<Result<Vec<_>, _>>()?
    .try_into()
    .map_err(|_| {
        error(
            "invalid_configuration",
            "Trade-cost configuration is invalid.",
            2,
        )
    })?;

    Ok(BacktestRuntimeConfig {
        from_timestamp_micros: request.runtime.from_micros,
        to_timestamp_micros: request.runtime.to_micros,
        manage_open_orders_until_timestamp_micros: request
            .runtime
            .manage_open_orders_until_micros
            .unwrap_or(request.runtime.to_micros),
        warmup_lookback: request.runtime.warmup_lookback,
        active_from_minute: request.runtime.active_from_minute,
        active_until_minute: request.runtime.active_until_minute,
        excluded_weekdays_mask: request.runtime.excluded_weekdays_mask,
        initial_capital,
        quantity_step: numerical::fixed_point::Quantity::from_raw(snapshot.quantity_step.0),
        minimum_quantity: numerical::fixed_point::Quantity::from_raw(snapshot.minimum_quantity.0),
        quantity_multiplier,
        pnl_per_price_unit,
        initial_margin_rate: snapshot.initial_margin_rate,
        partial_fill_enabled: request.runtime.partial_fill_enabled,
        partial_fill_mode,
        partial_fill_ratio: request.runtime.partial_fill_ratio,
        max_participation_rate: request.runtime.max_participation_rate,
        cancel_unfilled_orders,
        slippage: SlippageConfig {
            enabled: request.runtime.slippage_enabled,
            mode: slippage_mode,
            direction: slippage_direction,
            distribution: slippage_distribution,
            pip_size: request.runtime.pip_size,
            fixed_pips: request.runtime.fixed_slippage,
            minimum_pips: request.runtime.minimum_slippage,
            maximum_pips: request.runtime.maximum_slippage,
            mean_pips: request.runtime.slippage_mean,
            standard_deviation_pips: request.runtime.slippage_standard_deviation,
            base_pips: request.runtime.base_slippage,
            volatility_factor: request.runtime.volatility_factor,
            volume_impact_factor: request.runtime.volume_impact_factor,
            spread_factor: request.runtime.spread_factor,
            random_seed: request.runtime.random_seed,
        },
        trade_costs_enabled: request.runtime.trade_costs.enabled,
        trade_costs,
        include_cash_flows: request.runtime.include_cash_flows,
    })
}

fn encode_uri_component(value: &str) -> String {
    // Preserve only unreserved URL bytes so credentials cannot alter URL structure.
    let mut encoded = String::with_capacity(value.len());
    for byte in value.bytes() {
        if byte.is_ascii_alphanumeric() || matches!(byte, b'-' | b'.' | b'_' | b'~') {
            encoded.push(char::from(byte));
        } else {
            encoded.push_str(&format!("%{byte:02X}"));
        }
    }
    encoded
}

fn format_host(host: &str) -> String {
    // Bracket IPv6 literals while leaving DNS names and IPv4 unchanged.
    if host.contains(':') && !host.starts_with('[') {
        format!("[{host}]")
    } else {
        host.to_string()
    }
}

fn map_repository_error(stage: &'static str, error_value: RepositoryError) -> ActionError {
    match error_value {
        RepositoryError::InvalidContractSpecification(_) => error(
            "invalid_contract",
            "The selected pair has an incomplete or invalid contract specification.",
            2,
        ),
        RepositoryError::RecordNotFound("market pair") => error(
            "invalid_contract",
            "The selected market pair does not exist.",
            2,
        ),
        RepositoryError::NoMarketData(_) | RepositoryError::RecordNotFound("timeframe") => error(
            "no_market_data",
            "No candles were found for the selected date range.",
            2,
        ),
        RepositoryError::Database(database_error) => database_failure(stage, database_error),
        repository_error => {
            eprintln!("Backtest {stage} repository error: {repository_error:?}");
            error(
                "invalid_configuration",
                "The backtest request could not be processed.",
                2,
            )
        }
    }
}

fn database_failure(stage: &'static str, database_error: sqlx::Error) -> ActionError {
    eprintln!("Backtest database {stage} failed: {database_error}");
    error(
        "database_failure",
        "The backtest database operation failed.",
        1,
    )
}

fn map_serializer_error(serializer_error: SerializerError) -> ActionError {
    match serializer_error {
        SerializerError::InvalidTimestamp | SerializerError::InvalidExecutionConfiguration => {
            error(
                "invalid_configuration",
                "The backtest output configuration is invalid.",
                2,
            )
        }
        SerializerError::InvalidResultShape => error(
            "serialization_failure",
            "The backtest result could not be serialized.",
            1,
        ),
    }
}

fn map_runtime_error(runtime_error: RuntimeError) -> ActionError {
    match runtime_error {
        RuntimeError::UnsupportedExecutionFeature(message) => {
            error("unsupported_value", message, 2)
        }
        RuntimeError::InvalidConfiguration(message) | RuntimeError::InvalidMarketData(message) => {
            error("invalid_value", message, 2)
        }
        RuntimeError::InsufficientMargin => error(
            "insufficient_margin",
            "The requested entry exceeds available capital.",
            2,
        ),
        RuntimeError::NumericOverflow(message) => error("overflow", message, 2),
        RuntimeError::Strategy(StrategyError::InvalidArgument) => {
            error("invalid_value", "Strategy input is invalid.", 2)
        }
        RuntimeError::Strategy(StrategyError::InvalidValue) => {
            error("invalid_value", "Strategy values are invalid.", 2)
        }
        RuntimeError::Strategy(StrategyError::Overflow) => {
            error("overflow", "Strategy calculation overflowed.", 2)
        }
    }
}

fn default_cpu_process_count() -> usize {
    1
}

fn default_include_related_pairs() -> bool {
    true
}

fn default_include_fundamentals() -> bool {
    true
}

fn default_warmup_lookback() -> usize {
    200
}

fn make_worker_config(
    request: &BacktestRequest,
    range: &WorkerRange,
    execution_key: &str,
) -> Result<Vec<u8>, ActionError> {
    let mut envelope = serde_json::to_value(request).map_err(|_| {
        error(
            "serialization_failure",
            "The worker configuration could not be serialized.",
            1,
        )
    })?;
    let object = envelope.as_object_mut().ok_or_else(|| {
        error(
            "serialization_failure",
            "The worker configuration has an invalid shape.",
            1,
        )
    })?;
    object.insert(
        "from".to_string(),
        serde_json::Value::String(range.from.clone()),
    );
    object.insert("schema_version".to_string(), serde_json::json!(1));
    object.insert(
        "execution_key".to_string(),
        serde_json::Value::String(execution_key.to_string()),
    );
    object.insert("worker_output".to_string(), serde_json::json!(true));
    object.insert("pair_run_id".to_string(), serde_json::json!(0));
    let runtime = object
        .get_mut("runtime")
        .and_then(serde_json::Value::as_object_mut)
        .ok_or_else(|| {
            error(
                "serialization_failure",
                "The worker runtime configuration has an invalid shape.",
                1,
            )
        })?;
    runtime.insert(
        "from_micros".to_string(),
        serde_json::json!(range.from_micros),
    );
    runtime.insert("to_micros".to_string(), serde_json::json!(range.to_micros));
    runtime.insert(
        "manage_open_orders_until_micros".to_string(),
        serde_json::json!(
            request
                .runtime
                .manage_open_orders_until_micros
                .unwrap_or(request.runtime.to_micros)
        ),
    );
    runtime.insert("cpu_process_count".to_string(), serde_json::json!(1));
    serde_json::to_vec(&envelope).map_err(|_| {
        error(
            "serialization_failure",
            "The worker configuration could not be serialized.",
            1,
        )
    })
}

fn run_worker(
    config: &[u8],
    execution_key: &str,
    worker_cpu_id: usize,
) -> Result<BacktestRuntimeResult, ActionError> {
    let executable = std::env::current_exe()
        .map_err(|_| error("worker_failure", "A backtest worker could not start.", 1))?;
    let mut child = Command::new(executable)
        .arg("--key")
        .arg(execution_key)
        .arg("--config")
        .arg("-")
        .env("NIKAIDO_BACKTEST_WORKER_CPU_ID", worker_cpu_id.to_string())
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .map_err(|_| error("worker_failure", "A backtest worker could not start.", 1))?;
    let Some(mut stdin) = child.stdin.take() else {
        terminate_worker(&mut child)?;
        return Err(error(
            "worker_failure",
            "A backtest worker could not receive its configuration.",
            1,
        ));
    };
    if stdin.write_all(config).is_err() {
        drop(stdin);
        terminate_worker(&mut child)?;
        return Err(error(
            "worker_failure",
            "A backtest worker could not receive its configuration.",
            1,
        ));
    }
    drop(stdin);
    let output = child
        .wait_with_output()
        .map_err(|_| error("worker_failure", "A backtest worker failed.", 1))?;
    if !output.status.success() {
        return Err(error("worker_failure", "A backtest worker failed.", 1));
    }
    let response: serde_json::Value = serde_json::from_slice(&output.stdout).map_err(|_| {
        error(
            "worker_failure",
            "A backtest worker returned invalid output.",
            1,
        )
    })?;
    if response
        .get("execution_key")
        .and_then(serde_json::Value::as_str)
        != Some(execution_key)
        || response.get("status").and_then(serde_json::Value::as_str) != Some("completed")
    {
        return Err(error("worker_failure", "A backtest worker failed.", 1));
    }
    response
        .get("result")
        .cloned()
        .ok_or_else(|| error("worker_failure", "A backtest worker returned no result.", 1))
        .and_then(|result| {
            serde_json::from_value(result).map_err(|_| {
                error(
                    "worker_failure",
                    "A backtest worker returned invalid output.",
                    1,
                )
            })
        })
}

fn terminate_worker(child: &mut Child) -> Result<(), ActionError> {
    if child.kill().is_err()
        && child
            .try_wait()
            .map_err(|_| error("worker_failure", "A backtest worker could not stop.", 1))?
            .is_none()
    {
        return Err(error(
            "worker_failure",
            "A backtest worker could not stop.",
            1,
        ));
    }
    child
        .wait()
        .map(|_| ())
        .map_err(|_| error("worker_failure", "A backtest worker could not stop.", 1))
}

fn map_merge_error(_error: MergeError) -> ActionError {
    error(
        "portfolio_merge_failure",
        "The parallel backtest results could not be synchronized.",
        1,
    )
}

fn map_cpu_reservation_error(error_value: CpuReservationError) -> ActionError {
    match error_value {
        CpuReservationError::CgroupUnavailable => error(
            "cpu_reservation_unavailable",
            "The configured isolated cgroup v2 CPU reservation is unavailable.",
            2,
        ),
        CpuReservationError::CgroupNotIsolated => error(
            "cpu_reservation_unavailable",
            "Backtest workers must run in an isolated cgroup v2 CPU partition.",
            2,
        ),
        CpuReservationError::InsufficientCpus => error(
            "insufficient_cpu",
            "The isolated CPU partition does not have enough CPUs for all workers.",
            2,
        ),
        CpuReservationError::ReservationBusy => error(
            "cpu_reservation_busy",
            "The isolated CPU partition is reserved or contains another process.",
            2,
        ),
        CpuReservationError::LockUnavailable => error(
            "cpu_lock_unavailable",
            "The configured CPU reservation lock directory is unavailable.",
            2,
        ),
    }
}

fn validate_parallel_worker_count(actual: usize, requested: usize) -> Result<(), ActionError> {
    if actual == requested {
        return Ok(());
    }
    Err(error(
        "insufficient_parallel_work",
        "The requested worker count exceeds the available candle ranges.",
        2,
    ))
}

fn error(code: &'static str, message: &'static str, exit_code: u8) -> ActionError {
    ActionError {
        code,
        message,
        exit_code,
    }
}

#[cfg(test)]
#[path = "../../tests/unit/action/run_database_backtest_action_test.rs"]
mod tests;
