# Persisted evaluation results service

This standalone Rust service loads persisted successful pair results for one
backtest run. Set `pair_run_id` to a positive ID to load one pair; set it to
zero to load all successful pairs in ID order. Results include their decision
arrays, and the loader preserves the legacy unbounded JSON-size policy.

Invoke it through the control plane:

```text
control-plane persisted-evaluation-results --key <execution-key> --config <private-json-file>
```

The versioned JSON envelope uses the `persisted_evaluation_results` operation,
an `input` object containing `run_id` and `pair_run_id`, and a `database`
object with the resolved MySQL connection.

Run checks from this directory:

```sh
cargo fmt -- --check
cargo clippy --all-targets -- -D warnings
cargo test --all-targets
cargo build --release
```
