#![deny(unsafe_code)]

use std::env;
use std::fs;
use std::io::{self, Write};
use std::process::ExitCode;

use serde_json::{Value, json};
use session_evaluation_page::action::build_session_evaluation_page_action::{
    SessionEvaluationPageActionError, SessionEvaluationPageInput,
    build_session_evaluation_page_action,
};
use session_evaluation_page::kernel::action_arguments_input_parser::{
    ActionArguments, ParseActionArgumentsError, parse_action_arguments,
};
use session_evaluation_page::kernel::config_input_parser::{
    parse_config_input, parse_session_evaluation_page_input,
};

const EXIT_OK: u8 = 0;
const EXIT_INTERNAL: u8 = 1;
const EXIT_INVALID: u8 = 2;
const USAGE: &str = "Usage: <binary> --key <key> --config <file>";
const OPERATION: &str = "session_evaluation_page";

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
                "The evaluation configuration could not be opened.",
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
            "The evaluation service does not support this operation.",
            EXIT_INVALID,
        );
    }

    let parsed = match parse_session_evaluation_page_input(envelope.input) {
        Ok(input) => input,
        Err(error) => {
            return emit_failure(
                &action_args.execution_key,
                "invalid_evaluation_page",
                error.message(),
                EXIT_INVALID,
            );
        }
    };
    let input = SessionEvaluationPageInput {
        result_json: &parsed.result_json,
        page: parsed.page,
        page_size: parsed.page_size,
        cluster_count: parsed.cluster_count,
        selected_cluster: parsed.selected_cluster,
        output_capacity: usize::MAX,
    };
    let result = match build_session_evaluation_page_action(&input) {
        Ok(output) => match serde_json::from_str::<Value>(&output.json) {
            Ok(result) => result,
            Err(_) => {
                return emit_failure(
                    &action_args.execution_key,
                    "invalid_result",
                    "The evaluation page result could not be decoded.",
                    EXIT_INTERNAL,
                );
            }
        },
        Err(error) => {
            let message = match error {
                SessionEvaluationPageActionError::InvalidArgument => {
                    "The evaluation page input is invalid."
                }
                SessionEvaluationPageActionError::InvalidEvaluation => {
                    "The backtest result cannot be evaluated."
                }
                SessionEvaluationPageActionError::Overflow { .. } => {
                    "The evaluation page output exceeded its available capacity."
                }
            };
            return emit_failure(
                &action_args.execution_key,
                "invalid_evaluation_page",
                message,
                EXIT_INVALID,
            );
        }
    };
    emit_success(&action_args.execution_key, result)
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
