use serde::Deserialize;
use serde_json::Value;

#[derive(Debug, Deserialize)]
pub struct ConfigEnvelope {
    pub schema_version: u32,
    pub execution_key: String,
    pub operation: String,
    pub input: Value,
}

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PerformanceMetricsInput {
    pub initial_capital: f64,
    pub trades: Vec<Trade>,
    pub movements: Vec<Movement>,
}

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Trade {
    pub profit_loss: f64,
    pub has_profit_loss: bool,
    pub is_closed: bool,
    pub portfolio_entry_rejected: bool,
}

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Movement {
    pub timestamp_micros: i64,
    pub order_index: u64,
    pub fill_index: u64,
    pub capital_after: f64,
    pub portfolio_entry_rejected: bool,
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
            Self::MalformedJson => "The performance metrics configuration is not valid JSON.",
            Self::UnsupportedVersion => {
                "The performance metrics configuration version is unsupported."
            }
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
            Self::InvalidShape => "The performance metrics input is invalid.",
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

pub fn parse_performance_metrics_input(
    input: Value,
) -> Result<PerformanceMetricsInput, ParseInputError> {
    serde_json::from_value(input).map_err(|_| ParseInputError::InvalidShape)
}
