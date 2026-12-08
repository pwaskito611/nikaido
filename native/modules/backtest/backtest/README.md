# Database backtest service

This Rust CLI owns the single `run_database_backtest` action. The caller
provides a private, versioned JSON configuration through the control plane;
the control plane forwards the arguments unchanged:

```text
control-plane backtest --key <execution-key> --config <private-json-file>
```

The service validates the `schema_version` and execution key, connects to the
configured MySQL database, bulk-loads the market-data snapshot, calls its
built-in Rust strategy directly from the runtime, and returns a
`schema_version` / `execution_key` / `status` / `result` envelope. There is no
strategy shared library, C ABI, or FFI dependency. Persisted pair runs are
written by this service before success is returned. Configuration files
contain database credentials and must remain private.

Successful pair results are written transactionally to the normalized
`market_type_backtest_pair_summary`, `market_type_backtest_order_history`,
`market_type_backtest_order_fill`, `market_type_backtest_trade_cost`,
`market_type_backtest_order_observation`, `market_type_backtest_decision`, and
`market_type_backtest_cash_flow` tables. Pair-run result JSON is not persisted.
Evaluation services reconstruct temporary result values from these normalized
rows when needed; configuration and CLI request/response JSON remain transport
formats only. The migration drops the former `result` column, and historical
pair runs without normalized rows are not backfilled.
If MySQL leaves empty tables after an interrupted migration, rerunning the
migration removes those empty partial tables before recreating them; it refuses
to remove partial tables that contain data.
The overall evaluation page reads its paginated order history, intrabar
decisions, and rejected-order pages from the normalized tables. Pair and
overall evaluation services also read their analysis inputs from those tables
using a single-connection MySQL pool.

Only non-`none` strategy decisions are written to the decision table; all
intrabar events are still simulated. The pair summary stores the evaluated
candle count independently, and each order stores compact spread observations
for stress analysis. Existing runs without spread summaries continue to use
their persisted intrabar quote decisions as a compatibility fallback.

`runtime.cpu_process_count` defaults to `1` and accepts values from `1` through
`64`. A value greater than one runs
independent subprocess workers over balanced, non-overlapping candle-time
ranges. Each worker evaluates the configured number of preceding warmup
candles (default `200`) and continues managing positions opened in its range
through the overall requested end time. It does not accept new entries outside
its own range. The parent filters warmup/continuation decisions, retains only
non-`none` strategy decisions, merges order histories and cash flows, then
synchronizes order risk, fills, costs, and P&L against one starting-capital
pool before it writes the result. A request for multiple workers requires an
exact number of non-empty candle ranges; otherwise the request fails instead
of silently running fewer workers.

Multi-worker execution currently requires Linux and the service to be
configured with `NIKAIDO_BACKTEST_CPU_CGROUP` pointing to an OS-prepared cgroup
v2 `isolated` cpuset partition. The service moves itself into that partition
before loading data, so its `cgroup.procs` file and the common ancestor
cgroup's file must be writable by the service account. It verifies that the
partition provides at least the requested number of whole physical cores,
including all SMT siblings, and pins each worker to a different core. It
holds a process lock for the partition until the run finishes. If the
partition is missing, not isolated, busy, contains unrelated processes, or is
too small, the request fails before loading market data. Set
`NIKAIDO_BACKTEST_CPU_LOCK_DIR` to a service-owned, private directory shared by
all service instances using the partition. The OS must keep
non-backtest applications outside this partition; CPU hotplug and kernel
interrupt/housekeeping work are outside the service's control.
Set both environment variables for the Rust service process; they are not
fields in the per-backtest JSON request.

Internal workers receive their private versioned configuration over stdin
using `--config -`. The normal service invocation continues to use a config
file.

The runtime supports fixed-ratio and traded-volume partial fills, fixed,
dynamic, and seeded random slippage, transaction and holding costs, and
eligible dividend cash flows. These modes use fixed-point prices, quantities,
and money for runtime accounting. Volume participation uses traded volume;
missing or unavailable volume produces zero capacity, while tick and other
unsupported volume types are rejected. Holding costs are accrued from
consumed entry lots when exit fills are recorded.

Run the service checks and build from this directory:

```sh
cargo fmt -- --check
cargo clippy --all-targets -- -D warnings
cargo test
cargo build --release
```
