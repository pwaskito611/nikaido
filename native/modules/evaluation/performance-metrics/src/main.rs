#![deny(unsafe_code)]

use std::env;
use std::fs;
use std::io::{self, Write};
use std::process::ExitCode;

use performance_metrics::action::calculate_performance_metrics_action::{
    ActionError, calculate_performance_metrics_action,
};
use performance_metrics::kernel::action_arguments_input_parser::{
    ActionArguments, ParseActionArgumentsError, parse_action_arguments,
};
use performance_metrics::kernel::config_input_parser::{
    parse_config_input, parse_performance_metrics_input,
};
use serde_json::{Value, json};

const EXIT_OK: u8 = 0;
const EXIT_INTERNAL: u8 = 1;
const EXIT_INVALID: u8 = 2;
const USAGE: &str = "Usage: <binary> --key <key> --config <file>";
const OPERATION: &str = "performance_metrics";

fn main() -> ExitCode {
    run()
}

fn run() -> ExitCode {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let action_args = match parse_action_arguments(&args) {
        Ok(args) => args,
        Err(error) => {
            let message = match error {
                ParseActionArgumentsError::InvalidArguments => USAGE,
                ParseActionArgumentsError::NonUtf8ExecutionKey => {
                    "The execution key must be valid UTF-8."
                }
            };
            return emit_failure("", "invalid_arguments", message, EXIT_INVALID);
        }
    };
    execute(action_args)
}

fn execute(action_args: ActionArguments) -> ExitCode {
    let config_text = match fs::read_to_string(&action_args.config_path) {
        Ok(config) => config,
        Err(_) => {
            return emit_failure(
                &action_args.execution_key,
                "config_unavailable",
                "The performance metrics configuration could not be opened.",
                EXIT_INVALID,
            );
        }
    };
    let envelope = match parse_config_input(&config_text) {
        Ok(envelope) => envelope,
        Err(error) => {
            return emit_failure(
                &action_args.execution_key,
                error.code(),
                error.message(),
                EXIT_INVALID,
            );
        }
    };
    if envelope.execution_key != action_args.execution_key {
        return emit_failure(
            &action_args.execution_key,
            "invalid_configuration",
            "The execution key in the configuration does not match the CLI.",
            EXIT_INVALID,
        );
    }
    if envelope.operation != OPERATION {
        return emit_failure(
            &action_args.execution_key,
            "unsupported_operation",
            "The performance metrics service does not support this operation.",
            EXIT_INVALID,
        );
    }

    let parsed = match parse_performance_metrics_input(envelope.input) {
        Ok(input) => input,
        Err(error) => {
            return emit_failure(
                &action_args.execution_key,
                "invalid_evaluation_metrics",
                error.message(),
                EXIT_INVALID,
            );
        }
    };
    match calculate_performance_metrics_action(&parsed) {
        Ok(result) => match serde_json::to_value(result) {
            Ok(result) => emit_success(&action_args.execution_key, result),
            Err(_) => emit_failure(
                &action_args.execution_key,
                "invalid_result",
                "The performance metrics result could not be encoded.",
                EXIT_INTERNAL,
            ),
        },
        Err(error) => {
            let (code, message) = match error {
                ActionError::InvalidInput => (
                    "invalid_evaluation_metrics",
                    "The performance metrics input is invalid.",
                ),
                ActionError::InvalidTrade => (
                    "invalid_evaluation_trade",
                    "A trade or movement contains an invalid value.",
                ),
                ActionError::Overflow => (
                    "evaluation_overflow",
                    "The performance metrics calculation exceeded numeric limits.",
                ),
            };
            emit_failure(&action_args.execution_key, code, message, EXIT_INVALID)
        }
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
