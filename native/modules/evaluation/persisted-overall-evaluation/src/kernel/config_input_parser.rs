use serde::Deserialize;
use serde_json::Value;

#[derive(Debug, Deserialize)]
pub struct ConfigEnvelope {
    pub schema_version: u32,
    pub execution_key: String,
    pub operation: String,
    pub input: Value,
    pub database: DatabaseConfig,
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
pub struct PersistedOverallEvaluationInput {
    pub run_id: u64,
    pub configuration_json: String,
    pub market_type_name: String,
    #[serde(default = "include_decisions_by_default")]
    pub include_decisions: bool,
}

fn include_decisions_by_default() -> bool {
    true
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
            Self::MalformedJson => {
                "The persisted overall evaluation configuration is not valid JSON."
            }
            Self::UnsupportedVersion => {
                "The persisted overall evaluation configuration version is unsupported."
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
            Self::InvalidShape => "The persisted overall evaluation input is invalid.",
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

pub fn parse_persisted_overall_evaluation_input(
    input: Value,
) -> Result<PersistedOverallEvaluationInput, ParseInputError> {
    serde_json::from_value(input).map_err(|_| ParseInputError::InvalidShape)
}
