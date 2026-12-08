# Built-in strategy library

This Rust library owns the built-in strategy algorithm used by the
`backtest-database` service. The service calls `strategy::evaluate_strategy`
from its ordered intrabar event loop; it owns market-data loading, order
execution, fills, and capital accounting.

Run checks from this directory:

```sh
cargo fmt -- --check
cargo clippy --all-targets -- -D warnings
cargo test --all-targets
cargo build --release
```
