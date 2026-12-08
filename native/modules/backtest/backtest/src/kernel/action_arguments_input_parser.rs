//! Parses the CLI contract: exactly four tokens after the program name,
//! in the fixed `--key <key> --config <file>` order.
//! Checks syntax and shape only; Actions validate values and ranges.

use std::ffi::OsString;
use std::path::PathBuf;

pub struct ActionArguments {
    pub execution_key: String,
    pub config_path: PathBuf,
}

#[derive(Debug)]
pub enum ParseActionArgumentsError {
    InvalidTokenCount,
    WrongFlagOrder,
    NonUtf8Argument,
}

impl ParseActionArgumentsError {
    pub fn kind(&self) -> &'static str {
        "invalid_arguments"
    }

    pub fn message(&self) -> &'static str {
        "Usage: <binary> --key <key> --config <file>"
    }
}

pub fn parse_action_arguments_input(
    args: &[OsString],
) -> Result<ActionArguments, ParseActionArgumentsError> {
    // Step: enforce exactly four tokens (--key <key> --config <file>).
    let [key_flag, key_value, config_flag, config_path] = args else {
        return Err(ParseActionArgumentsError::InvalidTokenCount);
    };
    // Step: flags must appear in the fixed --key / --config order.
    if key_flag.as_os_str() != "--key" || config_flag.as_os_str() != "--config" {
        return Err(ParseActionArgumentsError::WrongFlagOrder);
    }
    // Step: the execution key appears in the JSON envelope, so it must be UTF-8.
    let execution_key = key_value
        .clone()
        .into_string()
        .map_err(|_| ParseActionArgumentsError::NonUtf8Argument)?;
    Ok(ActionArguments {
        execution_key,
        config_path: PathBuf::from(config_path),
    })
}
