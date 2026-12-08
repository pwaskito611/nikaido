# Performance metrics service

This Rust service owns the `performance_metrics` action and calculates closed
trade count, profit factor, and realized-equity drawdown statistics from the
trade and movement arrays supplied by Laravel.

Invoke it through the control plane:

```text
control-plane performance-metrics --key <execution-key> --config <private-json-file>
```

The service validates the versioned request envelope and emits the standard
`schema_version` / `execution_key` / `status` / `result` response.

Run checks from this directory:

```sh
cargo fmt -- --check
cargo clippy --all-targets -- -D warnings
cargo test --all-targets
cargo build --release
```
