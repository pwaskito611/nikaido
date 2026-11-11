# Backtest engine

## Purpose and scope

The backtest engine turns the strategy wired into Nikaido into a chronological,
intrabar event simulation. For a single pair, Laravel validates the request,
writes a private JSON configuration, starts the standalone native CLI, and
maps its completed JSON result into application contracts. C++ loads the
database snapshot and owns candle/event iteration, strategy execution, orders,
fills, costs, cash flows, capital, and
execution diagnostics. It is deterministic for fixed input and configuration
when seeded; it is not a broker simulator or a live-equity accounting system.

“Event-driven” here describes applying simulation state changes as the ordered
candle, order, and fill events are processed. It does not describe a general
application event bus or event-sourcing architecture. In shared-capital
market-type runs, each pair is simulated independently before recorded events
are replayed in timestamp order; see
[shared-capital simulation](shared-capital.md).

The main flow is implemented by
[`RunSpecificPairBacktestAction`](../../laravel/app/Feature/Backtest/Action/RunSpecificPairBacktestAction.php),
[`NativeEngine`](../../laravel/app/Platform/Native/NativeEngine.php),
[`RunDatabaseBacktestAction`](../../native/modules/backtest/Action/RunDatabaseBacktestAction.cpp),
and [`BacktestRuntime`](../../native/modules/backtest/Process/BacktestRuntime.cpp).
The PHP Action validates the selected pair's request and calls `NativeEngine`.
The engine resolves and loads the selected pair's candles, contract
specification, and optional cash flows. The native dispatcher selects the
backtest Action, which runs the complete C++ lifecycle. PHP maps only the
completed decision, order, fill, cash-flow, and summary records into
application contracts; it does not run a PHP strategy or simulation fallback.
The Workbench currently uses the fixed example strategy; it has no strategy
selector or per-run strategy-parameter editor. See the
[strategy guide](../user-guide/strategies.md) for its decision contract.

## Inputs and validation

The configured workflow selects a market pair, timeframe, date/time range,
initial capital, active schedule, excluded ISO weekdays, and optional
slippage, partial-fill, and trade-cost settings. HTTP validation requires
existing pair/timeframe records, positive capital, `from <= to`, and dates in
`Y-m-d H:i:s` form. Full-day mode is represented by both active-time boundaries
being false; otherwise each is `HH:MM`. Weekdays are ISO numbers 1 (Monday)
through 7 (Sunday).

The pair repository loads at most 200 candles before `from` for indicator
warm-up, then candles in the inclusive requested interval. Both groups are
restricted to the selected timeframe and sorted by `price_date`, then row ID.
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
    C["Write private JSON config and invoke native CLI"]
    D["C++ iterates candles/events and owns strategy/order/capital state"]
    E["C++ returns decisions, orders, fills, cash flows, and summary"]
    F["Map native rows into application result contracts"]
    A --> B --> C --> D --> E --> F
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
to the source candle volume. The native backtest module calculates volume
participation capacity and validates that liquidity is explicitly marked as
traded volume; missing or untyped volume yields no capacity, while tick and
unknown volume types are rejected. Dynamic slippage calculation, application
to the reference price, and source-range, traded-volume, and bid/ask validation
also run in the native backtest module. Laravel continues to choose fixed,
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

The built-in strategy calculates its indicators at candle `Close` in C++ and
emits a pending entry at the next candle's `Open`; it returns `None` at
intermediate phases. Rejected entry attempts are listed separately from
accepted order history with the rejection reason and source (pair engine or
shared portfolio).

The native runtime owns intrabar generation, the built-in strategy, order
transitions, partial-fill state, slippage, transaction and holding costs,
cash-flow eligibility, excursion updates, capital accounting, and final
aggregation. Laravel marshals the snapshot before the call and maps the
returned decision, order, fill, cash-flow, and summary rows to application
contracts; it does not iterate execution events or maintain simulation state
on this built-in path.

## Capital, fills, and result state

For each entry fill, the engine records quantity, price, timestamp, and source,
and deducts entry transaction costs from current capital through native
fixed-point arithmetic. For each exit fill, it calculates gross price P&L,
subtracts exit/holding costs, records net realized P&L, and adds that amount to
capital using the same native arithmetic. There is no notional reservation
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

With unchanged candle rows, strategy code, config, and ordering, the native
single-pair execution path is deterministic unless random slippage is enabled
without a configured seed. A configured seed uses the native xorshift stream.
The order-by-timestamp/ID query provides a stable order even for duplicate
timestamps, but duplicates remain bad input. Monte Carlo uses randomness
separately; it does not affect the backtest.

The native runtime requires exactly seven decision rows per candle and rejects
invalid input/output capacities before simulation. Entries without positive
quantity or stop/target, equal entry and stop prices, an unusable execution
price, and exits without a usable reference price are rejected. Missing candles
are not interpolated. OHLC data cannot establish
actual tick order; the selected path is an explicit reproducible assumption,
and gap-through execution remains approximate.

The native engine loads the built-in C++ strategy plugin by default and can
load another ABI-compatible plugin through `NIKAIDO_STRATEGY_LIBRARY`. The
Workbench does not provide a per-run strategy selector. The current strategy
plugin ABI returns signal, stop, target, and quantity decisions; it does not
include limit-entry intents. Some analyses use only closed trades or recorded
exit events; they do not add unrealized P&L or recreate a complete intrabar
equity curve.

## Verification and related documentation

Focused native coverage is in
[`backtest_execution_tests.cpp`](../../native/modules/backtest/tests/backtest_execution_tests.cpp)
and
[`backtest_api_integration_tests.cpp`](../../native/modules/backtest/tests/backtest_api_integration_tests.cpp).
Laravel boundary coverage is in
[`RunSpecificPairBacktestActionFeatureTest`](../../laravel/tests/Feature/RunSpecificPairBacktestActionFeatureTest.php).
Run the relevant tests with the commands in
[Running tests](../getting-started/running-tests.md).

Related: [Running backtests](../user-guide/running-backtests.md),
[market data](../user-guide/market-data.md),
[orders and positions](../user-guide/orders-and-positions.md),
[transaction costs](transaction-costs.md), and
[performance metrics](performance-metrics.md).
