# Monte Carlo service

This standalone service simulates final equity and maximum drawdown
distributions from an in-memory trade sample. It supports shuffle sampling
without replacement and bootstrap sampling with replacement, using either
fixed monetary P/L or compounded returns. Seeded simulations use the legacy
MT19937 random sequence for reproducible results.

Invoke it through the control plane:

```text
control-plane monte-carlo --key <execution-key> --config <private-json-file>
```

The versioned JSON envelope supports two operations:

- `monte_carlo` carries `trades`, `simulation_count`,
  `trades_per_simulation`, `method`, `risk_model`, `initial_capital`, and
  `random_seed` in `input`. This operation does not access the database.
- `persisted_pair_monte_carlo` carries `run_id`, `pair_run_id`, simulation
  settings, and drawdown threshold in `input`, plus a resolved MySQL connection
  in `database`. The service loads the one successful pair result and simulates
  its closed orders.
- `persisted_overall_monte_carlo` carries `run_id`, simulation settings,
  persisted run configuration, and market-type name in `input`, plus a resolved
  MySQL connection in `database`. The service loads successful pair results,
  combines their orders using the persisted overall evaluation rules, then
  simulates the combined closed trades.

Run checks from this directory:

```sh
cargo fmt -- --check
cargo clippy --all-targets -- -D warnings
cargo test --all-targets
cargo build --release
```
