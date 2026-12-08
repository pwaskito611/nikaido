# Persisted pair metrics service

This Rust service owns the `persisted_pair_metrics` action. It loads a single
successful pair result from MySQL using the supplied run IDs and calculates
closed-trade count, profit factor, and drawdown statistics.

Invoke it through the control plane:

```text
control-plane persisted-pair-metrics --key <execution-key> --config <private-json-file>
```

The request uses the standard versioned JSON envelope, with `run_id` and
`pair_run_id` in `input` and the resolved MySQL connection in `database`.

Run checks from this directory:

```sh
cargo fmt -- --check
cargo clippy --all-targets -- -D warnings
cargo test --all-targets
cargo build --release
```
