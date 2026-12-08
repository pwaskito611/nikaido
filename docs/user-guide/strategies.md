# Strategies

## Current strategy

The backtest service invokes its built-in Rust strategy directly from the
runtime. It does not load a shared library and has no strategy C ABI or FFI
adapter. The Workbench does not provide a strategy selector or a form for
editing strategy rules.

The illustrative strategy is implemented in the root Rust library at
[`strategy.rs`](../../src/src/strategy.rs) and is called by the backtest
service for every intrabar event. It uses fast and slow EMAs (20 and 50
periods) with a 200-candle trend filter.
It evaluates completed candle closes, carries a qualifying signal to the next
candle's open, places the stop at the previous candle's opposite extreme,
requests risk of 1% of current capital, and targets twice the stop distance.
These are code rules, not user-configurable parameters or trading
recommendations.

## Event and order ownership

Each candle is presented as seven ordered intrabar phases: open, low, mid-low,
midpoint, mid-high, high, and close. The strategy receives the current event,
prior-candle price observations, and its own explicit strategy state. It does
not receive future candles. The runtime owns order validation, fills, costs,
exits, and capital accounting; strategy decisions do not create database
records or execute orders directly.

For each worker, strategy history is warmed from the configured number of
preceding candles. The default lookback is `200`; set
`runtime.warmup_lookback` to change it. Warmup events update indicators but
cannot open positions.

## Parallel processing

Set `runtime.cpu_process_count` in the backtest request to choose the number of
worker processes. It defaults to `1`, which keeps execution in one process;
the accepted range is `1` through `64`.
Values above one split unique candle timestamps into balanced, non-overlapping
ranges. Each worker warms its strategy state, and may enter positions only
inside its assigned range.

If a worker reaches the end of its range with an open order, it continues
managing that order through the overall requested end time. New entry signals
outside the worker's range are ignored, not recorded as rejected entries. The
parent merges only decisions owned by each range, combines orders and cash
flows, and synchronizes allocations and realized accounting against one
starting-capital pool. This is post-simulation synchronization; workers do not
share a live strategy state or live portfolio during candle iteration.

On Linux, multi-worker execution requires `NIKAIDO_BACKTEST_CPU_CGROUP` to
point to a dedicated cgroup v2 `isolated` cpuset partition prepared by the
system administrator. The service moves itself into that partition before
loading market data, checks for enough whole exclusive physical cores
(including SMT siblings), and pins each worker to a different core. It returns
an error if the reservation is unavailable or already in use. The partition
must not contain unrelated applications. A request also fails if there are
not enough candle ranges to start exactly the requested number of workers.
The service account must be allowed to move its own process into the configured
cgroup (including common-ancestor permissions) and use the shared lock
directory; see the
[backtest engine guide](../features/backtest-engine.md).

## Rust implementation and checks

Run the backtest service checks from its project directory:

```sh
cargo fmt -- --check
cargo clippy --all-targets -- -D warnings
cargo test
```

See the [backtest engine guide](../features/backtest-engine.md) for execution,
capital, and accounting limitations.
