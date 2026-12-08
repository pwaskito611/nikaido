# Session evaluation page

This Rust module builds the bounded evaluation-page response for an in-memory
backtest result. Laravel invokes it through the Rust control plane:

```text
control-plane evaluation --key <execution-key> --config <private-json-file>
```

The service accepts the versioned `operation` / `input` envelope and returns
the standard `schema_version` / `execution_key` / `status` / `result` envelope.
It does not depend on the legacy C API.

The action validates pagination and cluster options, wraps the result as a
single pair run, then returns compact order rows, paginated decision and
rejection rows, performance metrics, cost summaries, cluster analysis, and a
capital chart. The returned `output_size` is the JSON byte length.

Run checks from this directory:

```sh
cargo fmt -- --check
cargo clippy --all-targets -- -D warnings
cargo test
cargo build --release
```
