use serde::Deserialize;
use serde_json::Value;

#[derive(Debug, Deserialize)]
pub struct ConfigEnvelope {
    pub schema_version: u32,
    pub execution_key: String,
    pub operation: String,
    pub input: Value,
    #[serde(default)]
    pub database: Option<DatabaseConfig>,
}

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct DatabaseConfig {
    pub host: String,
    pub username: String,
    pub password: String,
    pub database: String,
    pub port: u16,
}

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct MonteCarloInput {
    pub trades: Vec<MonteCarloTradeInput>,
    pub simulation_count: u64,
    pub trades_per_simulation: u64,
    pub method: i32,
    pub risk_model: i32,
    pub initial_capital: f64,
    pub random_seed: u32,
}

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct MonteCarloTradeInput {
    pub profit_loss: f64,
    pub capital_at_open: Option<f64>,
}

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PersistedMonteCarloInput {
    pub run_id: u64,
    pub pair_run_id: u64,
    pub simulation_count: u64,
    pub trades_per_simulation: u64,
    pub method: i32,
    pub risk_model: i32,
    pub initial_capital: f64,
    pub drawdown_threshold_percent: f64,
    pub random_seed: u32,
}

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PersistedOverallMonteCarloInput {
    pub run_id: u64,
    pub pair_run_id: u64,
    pub simulation_count: u64,
    pub trades_per_simulation: u64,
    pub method: i32,
    pub risk_model: i32,
    pub initial_capital: f64,
    pub drawdown_threshold_percent: f64,
    pub random_seed: u32,
    pub configuration_json: String,
    pub market_type_name: String,
}

#[derive(Debug, PartialEq, Eq)]
pub enum ParseConfigError {
    MalformedJson,
    UnsupportedVersion,
}

impl ParseConfigError {
    pub fn code(&self) -> &'static str {
        match self {
            Self::MalformedJson => "invalid_configuration",
            Self::UnsupportedVersion => "unsupported_version",
        }
    }

    pub fn message(&self) -> &'static str {
        match self {
            Self::MalformedJson => "The Monte Carlo configuration is not valid JSON.",
            Self::UnsupportedVersion => "The Monte Carlo configuration version is unsupported.",
        }
    }
}

#[derive(Debug, PartialEq, Eq)]
pub enum ParseInputError {
    InvalidShape,
}

impl ParseInputError {
    pub fn message(&self) -> &'static str {
        match self {
            Self::InvalidShape => "The Monte Carlo input is invalid.",
        }
    }
}

pub fn parse_config_input(text: &str) -> Result<ConfigEnvelope, ParseConfigError> {
    let envelope: ConfigEnvelope =
        serde_json::from_str(text).map_err(|_| ParseConfigError::MalformedJson)?;
    if envelope.schema_version != 1 {
        return Err(ParseConfigError::UnsupportedVersion);
    }
    Ok(envelope)
}

pub fn parse_monte_carlo_input(input: Value) -> Result<MonteCarloInput, ParseInputError> {
    serde_json::from_value(input).map_err(|_| ParseInputError::InvalidShape)
}

pub fn parse_persisted_monte_carlo_input(
    input: Value,
) -> Result<PersistedMonteCarloInput, ParseInputError> {
    serde_json::from_value(input).map_err(|_| ParseInputError::InvalidShape)
}

pub fn parse_persisted_overall_monte_carlo_input(
    input: Value,
) -> Result<PersistedOverallMonteCarloInput, ParseInputError> {
    serde_json::from_value(input).map_err(|_| ParseInputError::InvalidShape)
}
