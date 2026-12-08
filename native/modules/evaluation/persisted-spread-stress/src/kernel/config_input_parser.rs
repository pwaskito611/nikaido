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
pub struct PersistedSpreadStressInput {
    pub result_json: String,
    pub addition_pips: f64,
    pub synthetic: bool,
    pub output_capacity_limit: usize,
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
            Self::MalformedJson => "The persisted spread stress configuration is not valid JSON.",
            Self::UnsupportedVersion => {
                "The persisted spread stress configuration version is unsupported."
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
            Self::InvalidShape => "The persisted spread stress input is invalid.",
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

pub fn parse_persisted_spread_stress_input(
    input: Value,
) -> Result<PersistedSpreadStressInput, ParseInputError> {
    serde_json::from_value(input).map_err(|_| ParseInputError::InvalidShape)
}
