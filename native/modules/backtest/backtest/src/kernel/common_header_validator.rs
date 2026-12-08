//! Validates the common header of the versioned envelope: the execution key
//! must match the CLI. Version support is already enforced by the parser.

use crate::domain::envelope_version::EnvelopeVersion;
use crate::kernel::config_input_parser::ConfigEnvelope;

#[derive(Debug)]
pub enum CommonHeaderError {
    ExecutionKeyMismatch,
}

impl CommonHeaderError {
    pub fn kind(&self) -> &'static str {
        "invalid_configuration"
    }

    pub fn message(&self) -> &'static str {
        match self {
            CommonHeaderError::ExecutionKeyMismatch => {
                "The execution key in the configuration does not match the CLI."
            }
        }
    }
}

pub fn validate_common_header(
    envelope: &ConfigEnvelope,
    cli_execution_key: &str,
) -> Result<(), CommonHeaderError> {
    // Step: the envelope version was already parsed as a closed set.
    match envelope.version {
        EnvelopeVersion::V1 => {}
    }
    // Step: the envelope must carry the same execution key as the CLI.
    if envelope.execution_key != cli_execution_key {
        return Err(CommonHeaderError::ExecutionKeyMismatch);
    }
    Ok(())
}
