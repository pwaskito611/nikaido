use std::fs;
use std::io::Write;
use std::path::PathBuf;
use std::process::{Command, Stdio};
use std::time::{SystemTime, UNIX_EPOCH};

fn temporary_working_directory() -> Result<PathBuf, Box<dyn std::error::Error>> {
    let timestamp = SystemTime::now().duration_since(UNIX_EPOCH)?.as_nanos();
    let path = std::env::temp_dir().join(format!(
        "nikaido-control-plane-{}-{timestamp}",
        std::process::id()
    ));
    fs::create_dir(&path)?;
    Ok(path)
}

fn output(command: &mut Command) -> std::process::Output {
    match command.output() {
        Ok(output) => output,
        Err(error) => {
            eprintln!("Could not run control-plane test binary: {error}");
            std::process::exit(1);
        }
    }
}

#[test]
fn unknown_service_returns_a_typed_error_without_a_default_route() {
    let output = output(Command::new(env!("CARGO_BIN_EXE_control-plane")).arg("unknown-service"));

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(output.stderr, b"Unknown service: unknown-service\n");
    assert!(output.stdout.is_empty());
}

#[test]
fn configured_service_without_an_executable_returns_an_error() {
    let output = output(
        Command::new(env!("CARGO_BIN_EXE_control-plane"))
            .arg("backtest")
            .env_remove("NIKAIDO_BACKTEST_SERVICE"),
    );

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        output.stderr,
        b"Service executable is not configured: backtest\n"
    );
    assert!(output.stdout.is_empty());
}

#[test]
fn monte_carlo_service_without_an_executable_returns_an_error() {
    let output = output(
        Command::new(env!("CARGO_BIN_EXE_control-plane"))
            .arg("monte-carlo")
            .env_remove("NIKAIDO_MONTE_CARLO_SERVICE"),
    );

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        output.stderr,
        b"Service executable is not configured: monte-carlo\n"
    );
    assert!(output.stdout.is_empty());
}

#[test]
fn evaluation_service_without_an_executable_returns_an_error() {
    let output = output(
        Command::new(env!("CARGO_BIN_EXE_control-plane"))
            .arg("evaluation")
            .env_remove("NIKAIDO_EVALUATION_SERVICE"),
    );

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        output.stderr,
        b"Service executable is not configured: evaluation\n"
    );
    assert!(output.stdout.is_empty());
}

#[test]
fn performance_metrics_service_without_an_executable_returns_an_error() {
    let output = output(
        Command::new(env!("CARGO_BIN_EXE_control-plane"))
            .arg("performance-metrics")
            .env_remove("NIKAIDO_PERFORMANCE_METRICS_SERVICE"),
    );

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        output.stderr,
        b"Service executable is not configured: performance-metrics\n"
    );
    assert!(output.stdout.is_empty());
}

#[test]
fn persisted_pair_metrics_service_without_an_executable_returns_an_error() {
    let output = output(
        Command::new(env!("CARGO_BIN_EXE_control-plane"))
            .arg("persisted-pair-metrics")
            .env_remove("NIKAIDO_PERSISTED_PAIR_METRICS_SERVICE"),
    );

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        output.stderr,
        b"Service executable is not configured: persisted-pair-metrics\n"
    );
    assert!(output.stdout.is_empty());
}

#[test]
fn persisted_spread_stress_service_without_an_executable_returns_an_error() {
    let output = output(
        Command::new(env!("CARGO_BIN_EXE_control-plane"))
            .arg("persisted-spread-stress")
            .env_remove("NIKAIDO_PERSISTED_SPREAD_STRESS_SERVICE"),
    );

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        output.stderr,
        b"Service executable is not configured: persisted-spread-stress\n"
    );
    assert!(output.stdout.is_empty());
}

#[test]
fn persisted_stress_metrics_service_without_an_executable_returns_an_error() {
    let output = output(
        Command::new(env!("CARGO_BIN_EXE_control-plane"))
            .arg("persisted-stress-metrics")
            .env_remove("NIKAIDO_PERSISTED_STRESS_METRICS_SERVICE"),
    );

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        output.stderr,
        b"Service executable is not configured: persisted-stress-metrics\n"
    );
    assert!(output.stdout.is_empty());
}

#[test]
fn persisted_overall_evaluation_service_without_an_executable_returns_an_error() {
    let output = output(
        Command::new(env!("CARGO_BIN_EXE_control-plane"))
            .arg("persisted-overall-evaluation")
            .env_remove("NIKAIDO_PERSISTED_OVERALL_EVALUATION_SERVICE"),
    );

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        output.stderr,
        b"Service executable is not configured: persisted-overall-evaluation\n"
    );
    assert!(output.stdout.is_empty());
}

#[test]
fn persisted_evaluation_page_service_without_an_executable_returns_an_error() {
    let output = output(
        Command::new(env!("CARGO_BIN_EXE_control-plane"))
            .arg("persisted-evaluation-page")
            .env_remove("NIKAIDO_PERSISTED_EVALUATION_PAGE_SERVICE"),
    );

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        output.stderr,
        b"Service executable is not configured: persisted-evaluation-page\n"
    );
    assert!(output.stdout.is_empty());
}

#[test]
fn persisted_evaluation_results_service_without_an_executable_returns_an_error() {
    let output = output(
        Command::new(env!("CARGO_BIN_EXE_control-plane"))
            .arg("persisted-evaluation-results")
            .env_remove("NIKAIDO_PERSISTED_EVALUATION_RESULTS_SERVICE"),
    );

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(
        output.stderr,
        b"Service executable is not configured: persisted-evaluation-results\n"
    );
    assert!(output.stdout.is_empty());
}

#[cfg(unix)]
#[test]
fn forwards_arguments_and_child_output_and_exit_status_unchanged() {
    let mut command = Command::new(env!("CARGO_BIN_EXE_control-plane"));
    command
        .arg("backtest")
        .args([
            "-c",
            "read input; printf 'out:%s|%s|%s|%s|%s\\n' \"$input\" \"$1\" \"$2\" \"$3\" \"$4\"; printf 'err:%s\\n' \"$4\" >&2; exit 23",
            "fixture",
            "--key",
            "key value",
            "--config",
            "config.json",
        ])
        .env("NIKAIDO_BACKTEST_SERVICE", "/bin/sh")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    let mut child = match command.spawn() {
        Ok(child) => child,
        Err(error) => {
            eprintln!("Could not run control-plane test binary: {error}");
            std::process::exit(1);
        }
    };
    if let Some(mut stdin) = child.stdin.take() {
        if let Err(error) = stdin.write_all(b"input payload\n") {
            eprintln!("Could not write control-plane test input: {error}");
            std::process::exit(1);
        }
    }
    let output = match child.wait_with_output() {
        Ok(output) => output,
        Err(error) => {
            eprintln!("Could not collect control-plane test output: {error}");
            std::process::exit(1);
        }
    };

    assert_eq!(output.status.code(), Some(23));
    assert_eq!(
        output.stdout,
        b"out:input payload|--key|key value|--config|config.json\n"
    );
    assert_eq!(output.stderr, b"err:config.json\n");
}

#[cfg(unix)]
#[test]
fn forwards_evaluation_service_arguments_and_streams_unchanged() {
    let mut command = Command::new(env!("CARGO_BIN_EXE_control-plane"));
    command
        .arg("evaluation")
        .args([
            "-c",
            "read input; printf 'out:%s|%s|%s|%s|%s\\n' \"$input\" \"$1\" \"$2\" \"$3\" \"$4\"; printf 'err:%s\\n' \"$4\" >&2; exit 17",
            "fixture",
            "--key",
            "evaluation-key",
            "--config",
            "evaluation.json",
        ])
        .env("NIKAIDO_EVALUATION_SERVICE", "/bin/sh")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    let mut child = match command.spawn() {
        Ok(child) => child,
        Err(error) => {
            eprintln!("Could not run control-plane test binary: {error}");
            std::process::exit(1);
        }
    };
    if let Some(mut stdin) = child.stdin.take() {
        if let Err(error) = stdin.write_all(b"evaluation input\n") {
            eprintln!("Could not write control-plane test input: {error}");
            std::process::exit(1);
        }
    }
    let output = match child.wait_with_output() {
        Ok(output) => output,
        Err(error) => {
            eprintln!("Could not collect control-plane test output: {error}");
            std::process::exit(1);
        }
    };

    assert_eq!(output.status.code(), Some(17));
    assert_eq!(
        output.stdout,
        b"out:evaluation input|--key|evaluation-key|--config|evaluation.json\n"
    );
    assert_eq!(output.stderr, b"err:evaluation.json\n");
}

#[cfg(unix)]
#[test]
fn forwards_monte_carlo_service_arguments_and_streams_unchanged() {
    let mut command = Command::new(env!("CARGO_BIN_EXE_control-plane"));
    command
        .arg("monte-carlo")
        .args([
            "-c",
            "read input; printf 'out:%s|%s|%s|%s|%s\\n' \"$input\" \"$1\" \"$2\" \"$3\" \"$4\"; printf 'err:%s\\n' \"$4\" >&2; exit 17",
            "fixture",
            "--key",
            "monte-carlo-key",
            "--config",
            "monte-carlo.json",
        ])
        .env("NIKAIDO_MONTE_CARLO_SERVICE", "/bin/sh")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    let mut child = match command.spawn() {
        Ok(child) => child,
        Err(error) => {
            eprintln!("Could not run control-plane test binary: {error}");
            std::process::exit(1);
        }
    };
    if let Some(mut stdin) = child.stdin.take() {
        if let Err(error) = stdin.write_all(b"monte-carlo input\n") {
            eprintln!("Could not write control-plane test input: {error}");
            std::process::exit(1);
        }
    }
    let output = match child.wait_with_output() {
        Ok(output) => output,
        Err(error) => {
            eprintln!("Could not collect control-plane test output: {error}");
            std::process::exit(1);
        }
    };

    assert_eq!(output.status.code(), Some(17));
    assert_eq!(
        output.stdout,
        b"out:monte-carlo input|--key|monte-carlo-key|--config|monte-carlo.json\n"
    );
    assert_eq!(output.stderr, b"err:monte-carlo.json\n");
}

#[cfg(unix)]
#[test]
fn forwards_persisted_evaluation_page_service_arguments_and_streams_unchanged() {
    let mut command = Command::new(env!("CARGO_BIN_EXE_control-plane"));
    command
        .arg("persisted-evaluation-page")
        .args([
            "-c",
            "read input; printf 'out:%s|%s|%s|%s|%s\\n' \"$input\" \"$1\" \"$2\" \"$3\" \"$4\"; printf 'err:%s\\n' \"$4\" >&2; exit 19",
            "fixture",
            "--key",
            "page-key",
            "--config",
            "page.json",
        ])
        .env("NIKAIDO_PERSISTED_EVALUATION_PAGE_SERVICE", "/bin/sh")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    let mut child = match command.spawn() {
        Ok(child) => child,
        Err(error) => {
            eprintln!("Could not run control-plane test binary: {error}");
            std::process::exit(1);
        }
    };
    if let Some(mut stdin) = child.stdin.take() {
        if let Err(error) = stdin.write_all(b"input payload\n") {
            eprintln!("Could not write control-plane test input: {error}");
            std::process::exit(1);
        }
    }
    let output = match child.wait_with_output() {
        Ok(output) => output,
        Err(error) => {
            eprintln!("Could not collect control-plane test output: {error}");
            std::process::exit(1);
        }
    };

    assert_eq!(output.status.code(), Some(19));
    assert_eq!(
        output.stdout,
        b"out:input payload|--key|page-key|--config|page.json\n"
    );
    assert_eq!(output.stderr, b"err:page.json\n");
}

#[cfg(unix)]
#[test]
fn forwards_persisted_evaluation_results_service_arguments_and_streams_unchanged() {
    let mut command = Command::new(env!("CARGO_BIN_EXE_control-plane"));
    command
        .arg("persisted-evaluation-results")
        .args([
            "-c",
            "read input; printf 'out:%s|%s|%s|%s|%s\\n' \"$input\" \"$1\" \"$2\" \"$3\" \"$4\"; printf 'err:%s\\n' \"$4\" >&2; exit 29",
            "fixture",
            "--key",
            "results-key",
            "--config",
            "results.json",
        ])
        .env("NIKAIDO_PERSISTED_EVALUATION_RESULTS_SERVICE", "/bin/sh")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    let mut child = match command.spawn() {
        Ok(child) => child,
        Err(error) => {
            eprintln!("Could not run control-plane test binary: {error}");
            std::process::exit(1);
        }
    };
    if let Some(mut stdin) = child.stdin.take() {
        if let Err(error) = stdin.write_all(b"input payload\n") {
            eprintln!("Could not write control-plane test input: {error}");
            std::process::exit(1);
        }
    }
    let output = match child.wait_with_output() {
        Ok(output) => output,
        Err(error) => {
            eprintln!("Could not collect control-plane test output: {error}");
            std::process::exit(1);
        }
    };

    assert_eq!(output.status.code(), Some(29));
    assert_eq!(
        output.stdout,
        b"out:input payload|--key|results-key|--config|results.json\n"
    );
    assert_eq!(output.stderr, b"err:results.json\n");
}

#[cfg(unix)]
#[test]
fn forwards_performance_metrics_service_arguments_and_streams_unchanged() {
    let mut command = Command::new(env!("CARGO_BIN_EXE_control-plane"));
    command
        .arg("performance-metrics")
        .args([
            "-c",
            "read input; printf 'out:%s|%s|%s|%s|%s\\n' \"$input\" \"$1\" \"$2\" \"$3\" \"$4\"; printf 'err:%s\\n' \"$4\" >&2; exit 19",
            "fixture",
            "--key",
            "metrics-key",
            "--config",
            "metrics.json",
        ])
        .env("NIKAIDO_PERFORMANCE_METRICS_SERVICE", "/bin/sh")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    let mut child = match command.spawn() {
        Ok(child) => child,
        Err(error) => {
            eprintln!("Could not run control-plane test binary: {error}");
            std::process::exit(1);
        }
    };
    if let Some(mut stdin) = child.stdin.take() {
        if let Err(error) = stdin.write_all(b"metrics input\n") {
            eprintln!("Could not write control-plane test input: {error}");
            std::process::exit(1);
        }
    }
    let output = match child.wait_with_output() {
        Ok(output) => output,
        Err(error) => {
            eprintln!("Could not collect control-plane test output: {error}");
            std::process::exit(1);
        }
    };

    assert_eq!(output.status.code(), Some(19));
    assert_eq!(
        output.stdout,
        b"out:metrics input|--key|metrics-key|--config|metrics.json\n"
    );
    assert_eq!(output.stderr, b"err:metrics.json\n");
}

#[cfg(unix)]
#[test]
fn forwards_persisted_pair_metrics_service_arguments_and_streams_unchanged() {
    let mut command = Command::new(env!("CARGO_BIN_EXE_control-plane"));
    command
        .arg("persisted-pair-metrics")
        .args([
            "-c",
            "read input; printf 'out:%s|%s|%s|%s|%s\\n' \"$input\" \"$1\" \"$2\" \"$3\" \"$4\"; printf 'err:%s\\n' \"$4\" >&2; exit 29",
            "fixture",
            "--key",
            "persisted-key",
            "--config",
            "persisted.json",
        ])
        .env("NIKAIDO_PERSISTED_PAIR_METRICS_SERVICE", "/bin/sh")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    let mut child = match command.spawn() {
        Ok(child) => child,
        Err(error) => {
            eprintln!("Could not run control-plane test binary: {error}");
            std::process::exit(1);
        }
    };
    if let Some(mut stdin) = child.stdin.take() {
        if let Err(error) = stdin.write_all(b"persisted input\n") {
            eprintln!("Could not write control-plane test input: {error}");
            std::process::exit(1);
        }
    }
    let output = match child.wait_with_output() {
        Ok(output) => output,
        Err(error) => {
            eprintln!("Could not collect control-plane test output: {error}");
            std::process::exit(1);
        }
    };

    assert_eq!(output.status.code(), Some(29));
    assert_eq!(
        output.stdout,
        b"out:persisted input|--key|persisted-key|--config|persisted.json\n"
    );
    assert_eq!(output.stderr, b"err:persisted.json\n");
}

#[cfg(unix)]
#[test]
fn forwards_persisted_spread_stress_service_arguments_and_streams_unchanged() {
    let mut command = Command::new(env!("CARGO_BIN_EXE_control-plane"));
    command
        .arg("persisted-spread-stress")
        .args([
            "-c",
            "read input; printf 'out:%s|%s|%s|%s|%s\\n' \"$input\" \"$1\" \"$2\" \"$3\" \"$4\"; printf 'err:%s\\n' \"$4\" >&2; exit 31",
            "fixture",
            "--key",
            "spread-key",
            "--config",
            "spread.json",
        ])
        .env("NIKAIDO_PERSISTED_SPREAD_STRESS_SERVICE", "/bin/sh")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    let mut child = match command.spawn() {
        Ok(child) => child,
        Err(error) => {
            eprintln!("Could not run control-plane test binary: {error}");
            std::process::exit(1);
        }
    };
    if let Some(mut stdin) = child.stdin.take() {
        if let Err(error) = stdin.write_all(b"spread input\n") {
            eprintln!("Could not write control-plane test input: {error}");
            std::process::exit(1);
        }
    }
    let output = match child.wait_with_output() {
        Ok(output) => output,
        Err(error) => {
            eprintln!("Could not collect control-plane test output: {error}");
            std::process::exit(1);
        }
    };

    assert_eq!(output.status.code(), Some(31));
    assert_eq!(
        output.stdout,
        b"out:spread input|--key|spread-key|--config|spread.json\n"
    );
    assert_eq!(output.stderr, b"err:spread.json\n");
}

#[cfg(unix)]
#[test]
fn forwards_persisted_stress_metrics_service_arguments_and_streams_unchanged() {
    let mut command = Command::new(env!("CARGO_BIN_EXE_control-plane"));
    command
        .arg("persisted-stress-metrics")
        .args([
            "-c",
            "read input; printf 'out:%s|%s|%s|%s|%s\\n' \"$input\" \"$1\" \"$2\" \"$3\" \"$4\"; printf 'err:%s\\n' \"$4\" >&2; exit 33",
            "fixture",
            "--key",
            "stress-key",
            "--config",
            "stress.json",
        ])
        .env("NIKAIDO_PERSISTED_STRESS_METRICS_SERVICE", "/bin/sh")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    let mut child = match command.spawn() {
        Ok(child) => child,
        Err(error) => {
            eprintln!("Could not run control-plane test binary: {error}");
            std::process::exit(1);
        }
    };
    if let Some(mut stdin) = child.stdin.take() {
        if let Err(error) = stdin.write_all(b"stress input\n") {
            eprintln!("Could not write control-plane test input: {error}");
            std::process::exit(1);
        }
    }
    let output = match child.wait_with_output() {
        Ok(output) => output,
        Err(error) => {
            eprintln!("Could not collect control-plane test output: {error}");
            std::process::exit(1);
        }
    };

    assert_eq!(output.status.code(), Some(33));
    assert_eq!(
        output.stdout,
        b"out:stress input|--key|stress-key|--config|stress.json\n"
    );
    assert_eq!(output.stderr, b"err:stress.json\n");
}

#[cfg(unix)]
#[test]
fn forwards_persisted_overall_evaluation_service_arguments_and_streams_unchanged() {
    let mut command = Command::new(env!("CARGO_BIN_EXE_control-plane"));
    command
        .arg("persisted-overall-evaluation")
        .args([
            "-c",
            "read input; printf 'out:%s|%s|%s|%s|%s\\n' \"$input\" \"$1\" \"$2\" \"$3\" \"$4\"; printf 'err:%s\\n' \"$4\" >&2; exit 37",
            "fixture",
            "--key",
            "overall-key",
            "--config",
            "overall.json",
        ])
        .env("NIKAIDO_PERSISTED_OVERALL_EVALUATION_SERVICE", "/bin/sh")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    let mut child = match command.spawn() {
        Ok(child) => child,
        Err(error) => {
            eprintln!("Could not run control-plane test binary: {error}");
            std::process::exit(1);
        }
    };
    if let Some(mut stdin) = child.stdin.take() {
        if let Err(error) = stdin.write_all(b"overall input\n") {
            eprintln!("Could not write control-plane test input: {error}");
            std::process::exit(1);
        }
    }
    let output = match child.wait_with_output() {
        Ok(output) => output,
        Err(error) => {
            eprintln!("Could not collect control-plane test output: {error}");
            std::process::exit(1);
        }
    };

    assert_eq!(output.status.code(), Some(37));
    assert_eq!(
        output.stdout,
        b"out:overall input|--key|overall-key|--config|overall.json\n"
    );
    assert_eq!(output.stderr, b"err:overall.json\n");
}

#[cfg(unix)]
#[test]
fn logs_failed_service_response_and_forwards_it_unchanged() -> Result<(), Box<dyn std::error::Error>>
{
    let working_directory = temporary_working_directory()?;
    let response = r#"{"schema_version":1,"execution_key":"error-key","status":"failed","error":{"code":"invalid_value","message":"bad input"}}"#;
    let script = format!("printf '%s\\n' '{response}'; printf 'native diagnostic\\n' >&2; exit 2");
    let output = output(
        Command::new(env!("CARGO_BIN_EXE_control-plane"))
            .arg("persisted-stress-metrics")
            .args(["-c", &script, "fixture", "--key", "error-key"])
            .env("NIKAIDO_PERSISTED_STRESS_METRICS_SERVICE", "/bin/sh")
            .current_dir(&working_directory)
            .stdout(Stdio::piped())
            .stderr(Stdio::piped()),
    );

    assert_eq!(output.status.code(), Some(2));
    assert_eq!(output.stdout, format!("{response}\n").as_bytes());
    assert_eq!(output.stderr, b"native diagnostic\n");

    let log_path = working_directory.join("logs/native_error.log");
    let log = fs::read_to_string(&log_path)?;
    let record: serde_json::Value = serde_json::from_str(log.trim())?;
    assert_eq!(
        record.get("service").and_then(serde_json::Value::as_str),
        Some("persisted-stress-metrics")
    );
    assert_eq!(
        record
            .get("error")
            .and_then(|error| error.get("code"))
            .and_then(serde_json::Value::as_str),
        Some("invalid_value")
    );
    assert_eq!(
        record.get("stderr").and_then(serde_json::Value::as_str),
        Some("native diagnostic\n")
    );

    fs::remove_dir_all(working_directory)?;
    Ok(())
}
