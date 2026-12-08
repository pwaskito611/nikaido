# Persisted spread stress

This standalone Rust service calculates spread-addition scenarios from an
evaluation result supplied by Laravel. The evaluation action supplies session
results in a result envelope and passes through prepared persisted pair or
overall results, so the service uses the same order data and portfolio
transformation as the caller without accessing the database.

The service preserves observed spread sampling, synthetic mode, incremental
entry/exit costs, stop-loss touch/trigger detection, baseline/scenario P&L, and
the `no_observed_spread` failure contract. The configured output capacity
includes the trailing null byte used by the former C API, so results that do
not fit are rejected with `output_overflow`.

Build and test from this directory with:

```sh
cargo test --all-targets
cargo build --release
```
