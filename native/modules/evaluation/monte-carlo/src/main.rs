#![deny(unsafe_code)]

use std::env;
use std::fs;
use std::io::{self, Write};
use std::process::ExitCode;

use monte_carlo::action::run_monte_carlo_action::{ActionError, run_monte_carlo_action};
use monte_carlo::action::run_persisted_monte_carlo_action::run_persisted_monte_carlo_action;
use monte_carlo::action::run_persisted_overall_monte_carlo_action::run_persisted_overall_monte_carlo_action;
use monte_carlo::kernel::action_arguments_input_parser::{
    ActionArguments, ParseActionArgumentsError, parse_action_arguments,
};
use monte_carlo::kernel::config_input_parser::{
    DatabaseConfig, ParseInputError, parse_config_input, parse_monte_carlo_input,
    parse_persisted_monte_carlo_input, parse_persisted_overall_monte_carlo_input,
};
use serde_json::{Value, json};

const EXIT_OK: u8 = 0;
const EXIT_INTERNAL: u8 = 1;
const EXIT_INVALID: u8 = 2;
const USAGE: &str = "Usage: <binary> --key <key> --config <file>";
const OPERATION: &str = "monte_carlo";
const PERSISTED_OPERATION: &str = "persisted_pair_monte_carlo";
const PERSISTED_OVERALL_OPERATION: &str = "persisted_overall_monte_carlo";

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
                "The Monte Carlo configuration could not be opened.",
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
    let execution_key = envelope.execution_key;
    match envelope.operation.as_str() {
        OPERATION => {
            let input = match parse_monte_carlo_input(envelope.input) {
                Ok(input) => input,
                Err(ParseInputError::InvalidShape) => {
                    return emit_failure(
                        &execution_key,
                        "invalid_configuration",
                        ParseInputError::InvalidShape.message(),
                        EXIT_INVALID,
                    );
                }
            };
            match run_monte_carlo_action(&input) {
                Ok(result) => emit_success(&execution_key, result),
                Err(error) => emit_action_failure(&execution_key, error),
            }
        }
        PERSISTED_OPERATION => {
            execute_persisted_monte_carlo(&execution_key, envelope.input, envelope.database)
        }
        PERSISTED_OVERALL_OPERATION => {
            execute_persisted_overall_monte_carlo(&execution_key, envelope.input, envelope.database)
        }
        _ => emit_failure(
            &execution_key,
            "unsupported_operation",
            "The Monte Carlo service does not support this operation.",
            EXIT_INVALID,
        ),
    }
}

fn execute_persisted_overall_monte_carlo(
    execution_key: &str,
    input: Value,
    database: Option<DatabaseConfig>,
) -> ExitCode {
    let input = match parse_persisted_overall_monte_carlo_input(input) {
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
    let Some(database) = database else {
        return emit_failure(
            execution_key,
            "invalid_configuration",
            "Persisted overall Monte Carlo requires a database configuration.",
            EXIT_INVALID,
        );
    };
    let runtime = match tokio::runtime::Runtime::new() {
        Ok(runtime) => runtime,
        Err(_) => {
            return emit_failure(
                execution_key,
                "internal_error",
                "The Monte Carlo runtime could not start.",
                EXIT_INTERNAL,
            );
        }
    };
    match runtime.block_on(run_persisted_overall_monte_carlo_action(&input, &database)) {
        Ok(result) => emit_success(execution_key, result),
        Err(error) => emit_action_failure(execution_key, error),
    }
}

fn execute_persisted_monte_carlo(
    execution_key: &str,
    input: Value,
    database: Option<DatabaseConfig>,
) -> ExitCode {
    let input = match parse_persisted_monte_carlo_input(input) {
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
    let Some(database) = database else {
        return emit_failure(
            execution_key,
            "invalid_configuration",
            "Persisted Monte Carlo requires a database configuration.",
            EXIT_INVALID,
        );
    };
    let runtime = match tokio::runtime::Runtime::new() {
        Ok(runtime) => runtime,
        Err(_) => {
            return emit_failure(
                execution_key,
                "internal_error",
                "The Monte Carlo runtime could not start.",
                EXIT_INTERNAL,
            );
        }
    };
    match runtime.block_on(run_persisted_monte_carlo_action(&input, &database)) {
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
