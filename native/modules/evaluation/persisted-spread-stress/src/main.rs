#![deny(unsafe_code)]

use std::env;
use std::fs;
use std::io::{self, Write};
use std::process::ExitCode;

use persisted_spread_stress::action::calculate_persisted_spread_stress_action::{
    ActionError, calculate_persisted_spread_stress_action,
};
use persisted_spread_stress::kernel::config_input_parser::{
    ParseInputError, parse_config_input, parse_persisted_spread_stress_input,
};
use serde_json::{Value, json};

const EXIT_OK: u8 = 0;
const EXIT_INTERNAL: u8 = 1;
const EXIT_INVALID: u8 = 2;
const USAGE: &str = "Usage: <binary> --key <key> --config <file>";
const OPERATION: &str = "persisted_spread_stress";

fn main() -> ExitCode {
    run()
}

fn run() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    if args.len() != 4
        || args.first().is_none_or(|arg| arg != "--key")
        || args.get(2).is_none_or(|arg| arg != "--config")
    {
        return emit_failure("", "invalid_arguments", USAGE, EXIT_INVALID);
    }
    let Some(execution_key) = args.get(1).and_then(|arg| arg.to_str()) else {
        return emit_failure(
            "",
            "invalid_arguments",
            "The execution key must be valid UTF-8.",
            EXIT_INVALID,
        );
    };
    let Some(config_path) = args.get(3) else {
        return emit_failure("", "invalid_arguments", USAGE, EXIT_INVALID);
    };
    execute(execution_key, config_path)
}

fn execute(execution_key: &str, config_path: &std::ffi::OsStr) -> ExitCode {
    let config_text = match fs::read_to_string(config_path) {
        Ok(config) => config,
        Err(_) => {
            return emit_failure(
                execution_key,
                "config_unavailable",
                "The persisted spread stress configuration could not be opened.",
                EXIT_INVALID,
            );
        }
    };
    let envelope = match parse_config_input(&config_text) {
        Ok(envelope) => envelope,
        Err(error) => {
            return emit_failure(execution_key, error.code(), error.message(), EXIT_INVALID);
        }
    };
    if envelope.execution_key != execution_key {
        return emit_failure(
            execution_key,
            "invalid_configuration",
            "The execution key in the configuration does not match the CLI.",
            EXIT_INVALID,
        );
    }
    if envelope.operation != OPERATION {
        return emit_failure(
            execution_key,
            "unsupported_operation",
            "The persisted spread stress service does not support this operation.",
            EXIT_INVALID,
        );
    }
    let input = match parse_persisted_spread_stress_input(envelope.input) {
        Ok(input) => input,
        Err(ParseInputError::InvalidShape) => {
            return emit_failure(
                execution_key,
                "invalid_configuration",
                ParseInputError::InvalidShape.message(),
                EXIT_INVALID,
            );
        }
    };
    match calculate_persisted_spread_stress_action(&input) {
        Ok(result) => emit_success(execution_key, result),
        Err(error) => emit_action_failure(execution_key, error),
    }
}

fn emit_success(execution_key: &str, result: Value) -> ExitCode {
    write_response(
        &json!({
            "schema_version": 1,
            "execution_key": execution_key,
            "status": "completed",
            "result": result,
        }),
        EXIT_OK,
    )
}

fn emit_action_failure(execution_key: &str, error: ActionError) -> ExitCode {
    emit_failure(execution_key, error.code, error.message, error.exit_code)
}

fn emit_failure(execution_key: &str, code: &str, message: &str, exit_code: u8) -> ExitCode {
    write_response(
        &json!({
            "schema_version": 1,
            "execution_key": execution_key,
            "status": "failed",
            "error": {
                "code": code,
                "message": message,
            },
        }),
        exit_code,
    )
}

fn write_response(response: &Value, exit_code: u8) -> ExitCode {
    let mut output = io::stdout().lock();
    if serde_json::to_writer(&mut output, response).is_err() || writeln!(output).is_err() {
        return ExitCode::from(EXIT_INTERNAL);
    }
    ExitCode::from(exit_code)
}
