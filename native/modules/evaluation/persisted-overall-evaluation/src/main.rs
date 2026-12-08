#![deny(unsafe_code)]

use std::env;
use std::fs;
use std::io::{self, Write};
use std::process::ExitCode;

use persisted_overall_evaluation::action::combine_persisted_overall_evaluation_action::{
    ActionError, combine_persisted_overall_evaluation_action,
};
use persisted_overall_evaluation::kernel::action_arguments_input_parser::{
    ActionArguments, ParseActionArgumentsError, parse_action_arguments,
};
use persisted_overall_evaluation::kernel::config_input_parser::{
    ParseInputError, parse_config_input, parse_persisted_overall_evaluation_input,
};
use serde_json::{Value, json};

const EXIT_OK: u8 = 0;
const EXIT_INTERNAL: u8 = 1;
const EXIT_INVALID: u8 = 2;
const USAGE: &str = "Usage: <binary> --key <key> --config <file>";
const OPERATION: &str = "persisted_overall_evaluation";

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
                "The persisted overall evaluation configuration could not be opened.",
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
            "The persisted overall evaluation service does not support this operation.",
            EXIT_INVALID,
        );
    }
    let input = match parse_persisted_overall_evaluation_input(envelope.input) {
        Ok(input) => input,
        Err(ParseInputError::InvalidShape) => {
            return emit_failure(
                &action_args.execution_key,
                "invalid_configuration",
                ParseInputError::InvalidShape.message(),
                EXIT_INVALID,
            );
        }
    };
    let runtime = match tokio::runtime::Runtime::new() {
        Ok(runtime) => runtime,
        Err(_) => {
            return emit_failure(
                &action_args.execution_key,
                "internal_error",
                "The persisted overall evaluation runtime could not start.",
                EXIT_INTERNAL,
            );
        }
    };
    let output = runtime.block_on(combine_persisted_overall_evaluation_action(
        &input,
        &envelope.database,
    ));
    match output {
        Ok(result) => emit_success(&action_args.execution_key, result),
        Err(error) => emit_action_failure(&action_args.execution_key, error),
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
