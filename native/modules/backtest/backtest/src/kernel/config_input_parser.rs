//! Parses the config file into a typed, versioned request envelope.
//! Checks syntax and shape only; Actions validate values and ranges.

use serde::Deserialize;

use crate::domain::envelope_version::EnvelopeVersion;

#[derive(Debug)]
pub struct ConfigEnvelope {
    pub version: EnvelopeVersion,
    pub execution_key: String,
    pub payload: serde_json::Value,
}

#[derive(Deserialize)]
struct RawEnvelope {
    schema_version: u32,
    execution_key: String,
    #[serde(flatten)]
    payload: serde_json::Map<String, serde_json::Value>,
}

#[derive(Debug)]
pub enum ParseConfigError {
    MalformedJson,
    UnsupportedVersion,
}

impl ParseConfigError {
    pub fn message(&self) -> &'static str {
        match self {
            ParseConfigError::MalformedJson => "The execution configuration is not valid JSON.",
            ParseConfigError::UnsupportedVersion => {
                "The execution configuration version is unsupported."
            }
        }
    }
}

pub fn parse_config_input(text: &str) -> Result<ConfigEnvelope, ParseConfigError> {
    // Step: JSON parse into the raw wire shape.
    let raw: RawEnvelope =
        serde_json::from_str(text).map_err(|_| ParseConfigError::MalformedJson)?;
    // Step: map the version string to the closed set (never default).
    let version = match raw.schema_version {
        1 => EnvelopeVersion::V1,
        _ => return Err(ParseConfigError::UnsupportedVersion),
    };
    Ok(ConfigEnvelope {
        version,
        execution_key: raw.execution_key,
        payload: serde_json::Value::Object(raw.payload),
    })
}
