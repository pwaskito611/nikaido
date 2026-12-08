# Backtest engine

## Purpose and scope

The backtest engine turns the built-in Rust strategy into a chronological,
intrabar event simulation. The Rust service loads the database snapshot and
owns candle/event iteration, strategy execution, orders, fills, costs, cash
flows, capital, and execution diagnostics. It is deterministic for fixed input
and configuration when seeded; it is not a broker simulator or a live-equity
accounting system.

“Event-driven” here describes applying simulation state changes as the ordered
candle, order, and fill events are processed. It does not describe a general
application event bus or event-sourcing architecture. In shared-capital
market-type runs, each pair is simulated independently before recorded events
are replayed in timestamp order; see
[shared-capital simulation](shared-capital.md).

The main flow is implemented by
[`RunSpecificPairBacktestAction`](../../laravel/app/Feature/Backtest/Action/RunSpecificPairBacktestAction.php),
[`NativeEngine`](../../laravel/app/Platform/Native/NativeEngine.php),
[`RunDatabaseBacktestAction`](../../native/modules/backtest/backtest/src/action/run_database_backtest_action.rs),
and [`BacktestRuntime`](../../native/modules/backtest/backtest/src/process/run_backtest_runtime.rs).
The PHP Action validates the selected pair's request and calls `NativeEngine`.
`NativeEngine` writes the resolved database connection and execution inputs to
a private config file, then starts the Rust control plane. The control plane
forwards the command to the Rust service, which loads the selected pair's
candles, contract specification, and optional cash flows. PHP maps only the
completed decision, order, fill, cash-flow, and summary records into
application contracts; it does not run a PHP strategy or simulation fallback.
The Workbench currently uses the fixed example strategy; it has no strategy
selector or per-run strategy-parameter editor. See the
[strategy guide](../user-guide/strategies.md) for its decision contract.

## Inputs and validation

The configured workflow selects a market pair, timeframe, date/time range,
initial capital, active schedule, excluded ISO weekdays, and optional
slippage, partial-fill, trade-cost, CPU-worker, and strategy-context settings.
Workbench defaults come from `laravel/config/backtest.php` and can be overridden
with `NIKAIDO_BACKTEST_CPU_PROCESS_COUNT`, `NIKAIDO_BACKTEST_USE_FUNDAMENTALS`,
and `NIKAIDO_BACKTEST_USE_RELATED_PAIRS`. Defaults preserve current behavior:
one CPU worker, with fundamentals and related-pair context enabled. The form
can override each value for an individual run. HTTP validation requires
existing pair/timeframe records, positive capital, `from <= to`, and dates in
`Y-m-d H:i:s` form. Full-day mode is represented by both active-time boundaries
being false; otherwise each is `HH:MM`. Weekdays are ISO numbers 1 (Monday)
through 7 (Sunday).

Disabling related-pair context skips related-pair candle loading and excludes
related pairs from news and fundamental context; primary-pair context remains.
Disabling fundamentals skips fundamental observations without disabling related
candles or news. The CPU worker count applies per pair backtest; values above
one require the isolated CPU cgroup described below. Keep it at one for the
lowest resource use, especially for multi-pair runs whose jobs are already
queued independently.

The pair repository loads the configured number of candles before `from` for
indicator warm-up (default `200`), then candles in the inclusive requested
interval. Both groups are restricted to the selected timeframe and sorted by
`price_date`, then row ID.
Every candle is expanded into seven finite events. Warm-up events are consumed
to align indicator history, but candles earlier than `from` are not simulated.
No candle resampling, gap creation, or timezone conversion occurs.

`SpecificPairTestConfig` independently checks non-empty base/quote, ordered
dates, positive finite capital, positive optional IDs, and valid weekday
numbers. Configuration objects also validate slippage, fill ratios, and fee
components. Invalid execution data is surfaced as a validation or domain error;
missing candles and no candles in the active schedule are rejected rather than
returned as a successful zero-trade simulation.

## Execution lifecycle

```mermaid
flowchart TD
    A["Validate pair, timeframe, range, capital, and options"]
    B["Resolve pair/timeframe/date range and execution config"]
    C["Write private JSON config and invoke Rust control plane"]
    D["Rust service runs strategy and execution directly, or partitions work into subprocesses"]
    E["Parent merges worker decisions/orders and synchronizes portfolio capital"]
    F["Rust service returns decisions, orders, fills, cash flows, and summary"]
    G["Map service rows into application result contracts"]
    A --> B --> C --> D --> E --> F --> G
```

Each Strategy event contains only candles completed before the current candle,
plus the current intrabar point. Strategy never receives later points from the
same candle. The bullish path is `Open → Low → MidLow → Midpoint → MidHigh →
High → Close`; the bearish path is `Open → High → MidHigh → Midpoint → MidLow →
Low → Close`. A doji uses the bullish
path. Midpoint is the arithmetic midpoint of generic Low and High; bid/ask
midpoint quotes are estimated from their corresponding Low/High fields or from
the average observed candle spread when one side is missing. This is a
simulation assumption, not reconstructed tick history.

The candle's volume is split equally across its seven points; point volumes sum
to the source candle volume. The Rust backtest runtime calculates volume
participation capacity and validates that liquidity is explicitly marked as
traded volume; missing or untyped volume yields no capacity, while tick and
unknown volume types are rejected. Dynamic slippage calculation, application
to the reference price, and source-range, traded-volume, and bid/ask validation
also run in the Rust backtest runtime. Laravel continues to choose fixed,
dynamic, or random slippage and its direction. Market orders fill at the current
point's executable bid/ask or midpoint fallback. Limits, stops, and targets
are evaluated in path order, so the first level crossed wins instead of a
candle-wide stop-first rule. Existing stop and target monitoring continues
outside the active entry schedule; the schedule gates Strategy decisions, not
risk management.

Only one active order/position or pending entry can exist in the single-pair
process. The engine evaluates stop-loss before take-profit when both candle
extremes reach their levels. A strategy `Close` signal is handled only while
the candle is in the active schedule, and only after a price exit has not
already taken precedence. A `Close` uses the candle's open quote. See
[order types](order-types.md) and [limit orders](limit-orders.md) for fill
semantics.

The built-in Rust strategy calculates its indicators at candle `Close` and
emits a pending entry at the next candle's `Open`; it returns no signal at
intermediate phases. Rejected entry attempts are listed separately from
accepted order history with the rejection reason and source (pair engine or
portfolio synchronization).

The Rust runtime owns intrabar generation, the built-in strategy, order
transitions, partial-fill state, slippage, transaction and holding costs,
cash-flow eligibility, excursion updates, capital accounting, and final
aggregation. Laravel marshals the snapshot before the call and maps the
returned decision, order, fill, cash-flow, and summary rows to application
contracts; it does not iterate execution events or maintain simulation state
on this built-in path.

## Capital, fills, and result state

For each entry fill, the service records quantity, price, timestamp, and source,
and deducts entry transaction costs from current capital using fixed-point
arithmetic. For each exit fill, it calculates gross price P&L,
subtracts exit/holding costs, records net realized P&L, and adds that amount to
capital using fixed-point arithmetic. There is no notional reservation
in the single-pair engine, although entry attempts are checked against the
configured initial-margin requirement and current capital. The margin is not
reserved after opening. Open positions are not marked to market, and the
engine does not force liquidation at the end of the selected window; an
unfinished position has no completed-trade P&L.

Position quantity, instrument multiplier, and risk are distinct fields.
`units` use a multiplier of one; `contract` uses configured contract size as a
P&L multiplier; `lot` converts lots to position units using contract size.
Risk and quantity calculation details are in
[capital and position sizing](../user-guide/capital-and-position-sizing.md)
and [shared capital](shared-capital.md).

## Determinism, errors, and limitations

With unchanged candle rows, strategy code, config, and ordering, the Rust
single-pair execution path is deterministic unless random slippage is enabled
without a configured seed. A configured seed uses the Rust service's
deterministic random stream.
The order-by-timestamp/ID query provides a stable order even for duplicate
timestamps, but duplicates remain bad input. Monte Carlo uses randomness
separately; it does not affect the backtest.

For each candle the Rust runtime constructs seven ordered intrabar events and
rejects invalid timestamps, quotes, and execution inputs before simulation.
Entries without positive quantity or stop/target, equal entry and stop prices,
an unusable execution price, and exits without a usable reference price are
rejected. Missing candles are not interpolated. OHLC data cannot establish
actual tick order; the selected path is an explicit reproducible assumption,
and gap-through execution remains approximate.

All seven events are still evaluated and simulated, but only decisions whose
signal is not `none` are retained in the result and decision table. This is a
storage/output reduction, not a shortcut in strategy or order processing.
`evaluated_candle_count` is stored separately so candle coverage remains
accurate when a candle emitted no strategy decision. Orders and their fills,
costs, and lifecycle remain persisted independently.

While a position is open, the runtime also keeps a constant-size set of price
extremes and spread summaries. Spread summaries contain the fill-weighted
entry spread, the minimum and maximum observed spread, and whether usable
bid/ask quotes were available. Fluctuation and spread stress consume these
per-position summaries rather than requiring every intrabar quote decision.

The Rust backtest service calls its built-in strategy directly. It does not
load a shared library and has no strategy FFI or plugin ABI. The Workbench
does not provide a per-run strategy selector. Some analyses use only closed
trades or recorded exit events; they do not add unrealized P&L or recreate a
complete intrabar equity curve.

## Parallel processing

`runtime.cpu_process_count` defaults to `1` and accepts values from `1` through
`64`; a value greater than one runs
subprocess workers over balanced, non-overlapping ranges of unique candle
timestamps. Each worker warms strategy state from the configured preceding
candles, but only accepts entries within its assigned range. When a worker
reaches its range end with a position open, it continues processing that
position through the overall requested end time. Signals that would open a new
position outside its range are ignored, not recorded as rejected entries.

Workers initially size trades independently. The parent filters warmup and
continuation decisions, retains only non-`none` strategy decisions, merges
owned order histories and cash flows, then
replays entries, exits, and cash flows in timestamp order to scale order
quantities, risks, fees, and realized P&L against one starting-capital pool.
This is post-simulation portfolio synchronization, not a fully interleaved
strategy simulation. A multi-worker request runs exactly the requested number
of workers; if there are not enough non-empty candle ranges, it returns an
`insufficient_parallel_work` error instead of silently falling back to fewer
workers.

Multi-worker execution currently requires Linux. A multi-worker request first
requires `NIKAIDO_BACKTEST_CPU_CGROUP` to name an OS-prepared cgroup v2 cpuset
partition whose `cpuset.cpus.partition` is `isolated`. Set both this variable
and `NIKAIDO_BACKTEST_CPU_LOCK_DIR` in the Rust service's environment; they are
not backtest request fields. The service acquires a lock for that partition,
moves its process into it before database loading, and checks that the
partition provides at least the requested number of whole physical cores,
including all SMT siblings. Each worker is pinned to a different core. The
service account needs permission to write its PID to that cgroup's
`cgroup.procs` and the common ancestor cgroup. Missing configuration, a
non-isolated partition, an active reservation, or too few allowed cores
returns an error before data loading.
Worker subprocesses inherit the isolated cgroup. The lock directory must be
private to the service account and shared by every service instance using the
partition. The service also rejects a partition containing unrelated
processes. The partition must be dedicated to backtest processes; the service
cannot move unrelated applications out of it or prevent kernel housekeeping
and interrupts from using the machine.

## Verification and related documentation

Focused Rust runtime coverage is in
[`run_backtest_runtime.rs`](../../native/modules/backtest/backtest/src/process/run_backtest_runtime.rs),
with CLI and JSON-contract tests under
[`native/modules/backtest/backtest/tests/`](../../native/modules/backtest/backtest/tests/).
Laravel routing coverage is in
[`BacktestCliRoutingFeatureTest`](../../laravel/tests/Feature/BacktestCliRoutingFeatureTest.php).
Run the relevant tests with the commands in
[Running tests](../getting-started/running-tests.md).

Related: [Running backtests](../user-guide/running-backtests.md),
[market data](../user-guide/market-data.md),
[orders and positions](../user-guide/orders-and-positions.md),
[transaction costs](transaction-costs.md), and
[performance metrics](performance-metrics.md).
