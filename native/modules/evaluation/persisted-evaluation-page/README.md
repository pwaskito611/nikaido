# Persisted evaluation page service

This standalone Rust service loads one persisted pair result or all successful
pair results for a market-type run, then builds the bounded evaluation page.
Pair pages retain the complete pair decision history. Overall requests remove
per-pair decision arrays before portfolio combination, matching the former
persisted-page workflow.

Invoke it through the control plane:

```text
control-plane persisted-evaluation-page --key <execution-key> --config <private-json-file>
```

The versioned JSON envelope carries `run_id`, `pair_run_id`, pagination and
cluster values, and overall configuration metadata in `input`, plus the
resolved MySQL connection in `database`. Pair requests preserve the existing
unrestricted input-size policy; overall requests use the 16 MiB repository
limit. Pair-page responses include `persisted_analysis_result` with the full
pair result for optional native stress analyses; the presentation `result`
remains compact.

Run checks from this directory:

```sh
cargo fmt -- --check
cargo clippy --all-targets -- -D warnings
cargo test --all-targets
cargo build --release
```
