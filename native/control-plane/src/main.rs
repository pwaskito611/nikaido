#![forbid(unsafe_code)]

use std::env;
use std::ffi::{OsStr, OsString};
use std::fs::{self, OpenOptions};
use std::io::{self, Read, Write};
use std::process::{Child, Command, ExitStatus, Stdio};
use std::thread;
use std::time::{SystemTime, UNIX_EPOCH};

use serde_json::{Value, json};

const CAPTURE_LIMIT: usize = 64 * 1024;
const NATIVE_ERROR_LOG: &str = "logs/native_error.log";

enum ServiceError {
    UnknownService(OsString),
    ExecutableNotConfigured { service: &'static str },
}

fn main() {
    std::process::exit(run(env::args_os().skip(1)));
}

fn run(arguments: impl Iterator<Item = OsString>) -> i32 {
    let mut arguments = arguments;
    // The first argument selects a service; all remaining values stay opaque.
    let Some(service_name) = arguments.next() else {
        eprintln!("Usage: control-plane <service> [service arguments...]");

        return 2;
    };

    // Resolve only the executable configured for the selected service name.
    let service_path = match resolve_service(&service_name) {
        Ok(path) => path,
        Err(ServiceError::UnknownService(name)) => {
            eprintln!("Unknown service: {}", name.to_string_lossy());

            return 2;
        }
        Err(ServiceError::ExecutableNotConfigured { service }) => {
            eprintln!("Service executable is not configured: {service}");

            return 2;
        }
    };

    let service_name = service_name.to_string_lossy().into_owned();
    let mut service = Command::new(service_path);
    service
        .args(arguments)
        .stdin(Stdio::inherit())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());

    let child = match service.spawn() {
        Ok(child) => child,
        Err(error) => {
            eprintln!("Could not start service: {error}");

            return 1;
        }
    };

    forward_service_output(child, &service_name)
}

struct CapturedStream {
    bytes: Vec<u8>,
    truncated: bool,
}

fn forward_service_output(mut child: Child, service_name: &str) -> i32 {
    let Some(mut service_stdout) = child.stdout.take() else {
        eprintln!("The native service stdout stream was not available.");
        return 1;
    };
    let Some(mut service_stderr) = child.stderr.take() else {
        eprintln!("The native service stderr stream was not available.");
        return 1;
    };

    let stderr_thread = thread::spawn(move || {
        let stderr = io::stderr();
        let mut output = stderr.lock();
        relay_stream(&mut service_stderr, &mut output)
    });

    let stdout_capture = {
        let stdout = io::stdout();
        let mut output = stdout.lock();
        relay_stream(&mut service_stdout, &mut output)
    };
    let status = match child.wait() {
        Ok(status) => status,
        Err(error) => {
            eprintln!("Could not wait for native service: {error}");
            return 1;
        }
    };
    let stderr_capture = match stderr_thread.join() {
        Ok(Ok(captured)) => Some(captured),
        Ok(Err(error)) => {
            eprintln!("Could not forward native service stderr: {error}");
            None
        }
        Err(_) => {
            eprintln!("Could not collect native service stderr.");
            None
        }
    };
    let stdout_capture = match stdout_capture {
        Ok(captured) => Some(captured),
        Err(error) => {
            eprintln!("Could not forward native service stdout: {error}");
            None
        }
    };
    let exit_code = child_exit_code(&status);

    if let Some(response) = stdout_capture.as_ref().and_then(failed_response) {
        if let Err(error) =
            append_native_error_log(service_name, exit_code, &response, stderr_capture.as_ref())
        {
            eprintln!("Could not write native service error log: {error}");
        }
    }

    exit_code
}

fn relay_stream<R: Read, W: Write>(reader: &mut R, writer: &mut W) -> io::Result<CapturedStream> {
    let mut captured = Vec::with_capacity(CAPTURE_LIMIT);
    let mut truncated = false;
    let mut forwarding_error = None;
    let mut buffer = [0; 8192];

    loop {
        let bytes_read = match reader.read(&mut buffer) {
            Ok(0) => break,
            Ok(bytes_read) => bytes_read,
            Err(error) if error.kind() == io::ErrorKind::Interrupted => continue,
            Err(error) => return Err(error),
        };
        let capture_length = bytes_read.min(CAPTURE_LIMIT.saturating_sub(captured.len()));
        let bytes = buffer.get(..bytes_read).ok_or_else(|| {
            io::Error::other("The native service stream exceeded its read buffer.")
        })?;
        let captured_bytes = bytes
            .get(..capture_length)
            .ok_or_else(|| io::Error::other("The native service capture length was invalid."))?;
        captured.extend_from_slice(captured_bytes);
        truncated |= capture_length < bytes_read;

        if forwarding_error.is_none() {
            if let Err(error) = writer.write_all(bytes) {
                forwarding_error = Some(error);
            }
        }
    }

    if let Some(error) = forwarding_error {
        return Err(error);
    }
    writer.flush()?;

    Ok(CapturedStream {
        bytes: captured,
        truncated,
    })
}

fn failed_response(captured: &CapturedStream) -> Option<Value> {
    if captured.truncated {
        return None;
    }
    let response: Value = serde_json::from_slice(&captured.bytes).ok()?;
    (response.get("status").and_then(Value::as_str) == Some("failed")).then_some(response)
}

fn append_native_error_log(
    service_name: &str,
    exit_code: i32,
    response: &Value,
    stderr: Option<&CapturedStream>,
) -> io::Result<()> {
    fs::create_dir_all("logs")?;
    let timestamp_unix_ms = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map_err(io::Error::other)?
        .as_millis();
    let stderr_text = stderr.map_or_else(String::new, |captured| {
        String::from_utf8_lossy(&captured.bytes).into_owned()
    });
    let stderr_truncated = stderr.is_some_and(|captured| captured.truncated);
    let mut log = OpenOptions::new()
        .create(true)
        .append(true)
        .open(NATIVE_ERROR_LOG)?;
    let mut record = serde_json::to_vec(&json!({
        "timestamp_unix_ms": timestamp_unix_ms,
        "service": service_name,
        "exit_code": exit_code,
        "error": response.get("error"),
        "stderr": stderr_text,
        "stderr_truncated": stderr_truncated,
    }))
    .map_err(io::Error::other)?;
    record.push(b'\n');
    log.write_all(&record)?;
    log.flush()
}

fn child_exit_code(status: &ExitStatus) -> i32 {
    if let Some(code) = status.code() {
        return code;
    }

    #[cfg(unix)]
    {
        use std::os::unix::process::ExitStatusExt;

        match status.signal() {
            Some(signal) => 128 + signal,
            None => 1,
        }
    }

    #[cfg(not(unix))]
    {
        1
    }
}

fn resolve_service(service_name: &OsStr) -> Result<OsString, ServiceError> {
    let (display_name, environment_variable) = if service_name == OsStr::new("backtest") {
        ("backtest", "NIKAIDO_BACKTEST_SERVICE")
    } else if service_name == OsStr::new("monte-carlo") {
        ("monte-carlo", "NIKAIDO_MONTE_CARLO_SERVICE")
    } else if service_name == OsStr::new("evaluation") {
        ("evaluation", "NIKAIDO_EVALUATION_SERVICE")
    } else if service_name == OsStr::new("performance-metrics") {
        ("performance-metrics", "NIKAIDO_PERFORMANCE_METRICS_SERVICE")
    } else if service_name == OsStr::new("persisted-pair-metrics") {
        (
            "persisted-pair-metrics",
            "NIKAIDO_PERSISTED_PAIR_METRICS_SERVICE",
        )
    } else if service_name == OsStr::new("persisted-spread-stress") {
        (
            "persisted-spread-stress",
            "NIKAIDO_PERSISTED_SPREAD_STRESS_SERVICE",
        )
    } else if service_name == OsStr::new("persisted-stress-metrics") {
        (
            "persisted-stress-metrics",
            "NIKAIDO_PERSISTED_STRESS_METRICS_SERVICE",
        )
    } else if service_name == OsStr::new("persisted-overall-evaluation") {
        (
            "persisted-overall-evaluation",
            "NIKAIDO_PERSISTED_OVERALL_EVALUATION_SERVICE",
        )
    } else if service_name == OsStr::new("persisted-evaluation-results") {
        (
            "persisted-evaluation-results",
            "NIKAIDO_PERSISTED_EVALUATION_RESULTS_SERVICE",
        )
    } else if service_name == OsStr::new("persisted-evaluation-page") {
        (
            "persisted-evaluation-page",
            "NIKAIDO_PERSISTED_EVALUATION_PAGE_SERVICE",
        )
    } else {
        return Err(ServiceError::UnknownService(service_name.to_os_string()));
    };

    match env::var_os(environment_variable) {
        Some(path) if !path.is_empty() => Ok(path),
        _ => Err(ServiceError::ExecutableNotConfigured {
            service: display_name,
        }),
    }
}
