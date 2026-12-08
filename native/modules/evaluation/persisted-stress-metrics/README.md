# Persisted stress metrics

This Rust service calculates baseline and fluctuation-stress metrics for
session and persisted evaluation results. Laravel supplies session results
using the single-item `pair_runs` envelope and supplies prepared persisted
pair or combined overall results as JSON. The service applies the stress
scenario and returns the same 25-value metric layout used by the evaluation UI.

Laravel owns evaluation loading and overall portfolio preparation. This
service owns trade validation, scenario calculation, and metric aggregation;
it does not access the database.

Run checks from this directory:

```sh
cargo fmt -- --check
cargo clippy --all-targets -- -D warnings
cargo test --all-targets
cargo build --release
```
