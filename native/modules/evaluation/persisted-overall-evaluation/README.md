# Persisted overall evaluation service

This standalone Rust service loads successful pair-run results for a market
type run from MySQL, combines them using the configured separate or shared
capital model, and calculates portfolio performance metrics. Shared-capital
processing includes order allocation, fill and transaction-cost scaling, and
cash-flow adjustment.

Invoke it through the control plane:

```text
control-plane persisted-overall-evaluation --key <execution-key> --config <private-json-file>
```

The versioned JSON envelope carries `run_id`, `configuration_json`,
`market_type_name`, and optional `include_decisions` in `input`, plus the
resolved MySQL connection in `database`. The service defaults
`include_decisions` to `true`; callers may disable decision history to reduce
the result payload. Persisted evaluation input is limited to 16 MiB.

Laravel uses this service for persisted overall results, then passes the
combined result to the Rust session-evaluation-page service for bounded
pagination. The complete combined result remains available to persisted
stress analyses.

Run checks from this directory:

```sh
cargo fmt -- --check
cargo clippy --all-targets -- -D warnings
cargo test --all-targets
cargo build --release
```
