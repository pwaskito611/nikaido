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
pub struct PersistedStressMetricsInput {
    pub result_json: String,
    pub stress_parameter: f64,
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
            Self::MalformedJson => "The persisted stress metrics configuration is not valid JSON.",
            Self::UnsupportedVersion => {
                "The persisted stress metrics configuration version is unsupported."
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
            Self::InvalidShape => "The persisted stress metrics input is invalid.",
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

pub fn parse_persisted_stress_metrics_input(
    input: Value,
) -> Result<PersistedStressMetricsInput, ParseInputError> {
    serde_json::from_value(input).map_err(|_| ParseInputError::InvalidShape)
}
