//! `backtest-database` service entry point.
//!
//! CLI contract:
//!   <binary> --key <key> --config <file>
//!
//! Phases: PARSE -> LOAD -> VALIDATE -> EXECUTE -> OUTPUT.
//! Exit codes: 0 = success, 1 = internal failure, 2 = invalid args/config.
//! Errors are correlated with the request via `execution_key`.
//!
//! Main owns the process lifecycle, input/output, exit status and the outer
//! CLI response envelope. It contains no domain knowledge.

#![deny(unsafe_code)]

use std::ffi::OsString;
use std::fs;
use std::io::{self, Read, Write};
use std::path::Path;
use std::process::ExitCode;

use run_backtest::action::run_database_backtest_action::run_database_backtest_action;
use run_backtest::kernel::action_arguments_input_parser::parse_action_arguments_input;
use run_backtest::kernel::common_header_validator::validate_common_header;
use run_backtest::kernel::config_input_parser::parse_config_input;
use run_backtest::kernel::memory_config::resolve_memory_config;
use run_backtest::kernel::request_context::make_request_context;

/// CLI contract exit statuses.
const EXIT_OK: u8 = 0;
const EXIT_INTERNAL: u8 = 1;
const EXIT_INVALID: u8 = 2;

/// Usage message emitted for `invalid_arguments`.
const USAGE: &str = "Usage: <binary> --key <key> --config <file>";

fn main() -> ExitCode {
    run()
}

fn run() -> ExitCode {
    // Execution key is captured before any failure so error responses can be
    // correlated with the request that produced them.
    // ── Phase 1: PARSE ──
    // Parse the CLI shape only; the kernel parser checks syntax, not values.
    let args: Vec<OsString> = std::env::args_os().skip(1).collect();
    let action_args = match parse_action_arguments_input(&args) {
        Ok(args) => args,
        Err(err) => {
            return emit_failure("", err.kind(), USAGE, EXIT_INVALID);
        }
    };
    let execution_key = action_args.execution_key.clone();
    if let Some(worker_cpu_id) = std::env::var_os("NIKAIDO_BACKTEST_WORKER_CPU_ID") {
        let Some(worker_cpu_id) = worker_cpu_id.to_str().and_then(|value| value.parse().ok())
        else {
            return emit_failure(
                &execution_key,
                "worker_cpu_affinity_failure",
                "The worker CPU assignment is invalid.",
                EXIT_INTERNAL,
            );
        };
        if !pin_worker_to_cpu(worker_cpu_id) {
            return emit_failure(
                &execution_key,
                "worker_cpu_affinity_failure",
                "The worker could not be pinned to its assigned CPU.",
                EXIT_INTERNAL,
            );
        }
    }

    // ── Phase 2: LOAD ──
    // Read the config file from disk, then parse its JSON shape into the
    // typed, versioned request envelope.
    let config_text = match load_config_file(&action_args.config_path) {
        Ok(text) => text,
        Err(_) => {
            return emit_failure(
                &execution_key,
                "config_unavailable",
                "The execution configuration could not be opened.",
                EXIT_INVALID,
            );
        }
    };
    let envelope = match parse_config_input(&config_text) {
        Ok(envelope) => envelope,
        Err(err) => {
            return emit_failure(
                &execution_key,
                "invalid_configuration",
                err.message(),
                EXIT_INVALID,
            );
        }
    };

    // ── Phase 3: VALIDATE ──
    // Header shape only: supported version + matching execution key.
    if let Err(err) = validate_common_header(&envelope, &execution_key) {
        return emit_failure(&execution_key, err.kind(), err.message(), EXIT_INVALID);
    }

    // ── Phase 4: EXECUTE ──
    // Build the request-scoped context + arena, run the single action, and
    // drop the context (and its arena) before emitting output.
    let memory_config = resolve_memory_config(&envelope);
    let mut context = match make_request_context(&envelope, memory_config) {
        Ok(context) => context,
        Err(err) => {
            return emit_failure(&execution_key, err.kind(), err.message(), EXIT_INVALID);
        }
    };
    let outcome = match run_database_backtest_action(&mut context) {
        Ok(outcome) => outcome,
        Err(err) => {
            return emit_failure(&execution_key, err.kind(), err.message(), err.exit_code());
        }
    };
    // `context` (and its arena) drops here, before output.

    // ── Phase 5: OUTPUT ──
    // Service-specific serialization is a Process; the outer envelope is Main's.
    let payload = outcome.result;
    emit_success(&execution_key, &payload)
}

#[cfg(target_os = "linux")]
fn pin_worker_to_cpu(cpu_id: usize) -> bool {
    core_affinity::set_for_current(core_affinity::CoreId { id: cpu_id })
}

#[cfg(not(target_os = "linux"))]
fn pin_worker_to_cpu(_cpu_id: usize) -> bool {
    false
}

// === I/O helpers (Main owns input/output) ===

fn load_config_file(path: &Path) -> Result<String, std::io::Error> {
    if path == Path::new("-") {
        let mut config = String::new();
        io::stdin().read_to_string(&mut config)?;
        Ok(config)
    } else {
        fs::read_to_string(path)
    }
}

fn emit_success(execution_key: &str, payload: &serde_json::Value) -> ExitCode {
    let response = serde_json::json!({
        "schema_version": 1,
        "execution_key": execution_key,
        "status": "completed",
        "result": payload,
    });
    write_response(&response, EXIT_OK)
}

fn emit_failure(execution_key: &str, kind: &str, message: &str, exit_code: u8) -> ExitCode {
    let response = serde_json::json!({
        "schema_version": 1,
        "execution_key": execution_key,
        "status": "failed",
        "error": {
            "code": kind,
            "message": message,
        },
    });
    write_response(&response, exit_code)
}

fn write_response(response: &serde_json::Value, exit_code: u8) -> ExitCode {
    match serde_json::to_writer(io::stdout().lock(), response) {
        Ok(()) => {
            if writeln!(io::stdout().lock()).is_ok() {
                ExitCode::from(exit_code)
            } else {
                ExitCode::from(EXIT_INTERNAL)
            }
        }
        Err(_) => ExitCode::from(EXIT_INTERNAL),
    }
}
