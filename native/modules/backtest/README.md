# Backtest module

This module contains native order-execution decisions: selecting intrabar
quote/fallback prices, determining limit-entry eligibility/reference prices,
protecting slipped limit fills, and resolving pending exits, stop-loss and
take-profit triggers, and strategy-close requests in precedence order.
It also prepares entry sizing by normalizing the strategy quantity to the
contract step, calculating requested risk and P/L multiplier, and checking
initial margin against current capital. It also accounts for each entry fill's
weighted average price, position size, remaining entry quantity, and risk.
`RunBacktestAction` and `RunDatabaseBacktestAction` each own one versioned
request use case and compose these processes into the one-shot built-in-strategy
runtime. `nikaido_execute` dispatches `backtest/run` or the database-backed
operation to its corresponding Action. For the database-backed
operation, Laravel sends the resolved MySQL connection, pair/timeframe IDs,
date range, and execution configuration once; Native loads the required
snapshot and owns intrabar iteration, entry/exit order state, position
accounting, partial fills, capital updates, costs, slippage, and cash-flow
application. The built-in C++ strategy has no dependency on related-pair, news,
or fundamental datasets.

Intrabar price construction, partial-fill arithmetic, dynamic slippage and
random-slippage distribution sampling/price application, exit-fill P&L/cost accounting and weighted
close price, cash-flow eligibility and signed amounts, FIFO entry-notional-day calculation,
transaction-cost calculation, traded-volume capacity validation, and
portfolio-event ordering also belong to this module. Capital adjustments for
cash flows, entry costs, and exit P&L use fixed-point money, as do accumulated
per-component trade-cost totals. FIFO exit accounting also returns the
remaining entry-lot state for holding-cost computation. Transaction-cost
evaluation applies configured components to the entry or exit side and tracks
per-order charges as part of the native order state.

Adverse and favorable excursion prices are selected and compared against the
previous extrema in native code. Distance-to-stop and distance-to-take-profit
updates are also calculated in the native kernel. Laravel maps the returned
observations into its result contracts.

`Repository/BacktestDataRepository` uses ormpp to bulk-load pair contract data,
up to 200 warm-up candles, in-range candles, and eligible cash flows. It does
not perform queries from the execution loop. The database-backed C ABI request
uses this repository before invoking the runtime.

Single-pair requests return a typed C ABI payload containing candle rows, one
decision row per intrabar event, order rows, entry/exit fill rows, cash-flow
rows, contract metadata, and aggregate capital and P&L totals; Laravel maps
those rows into the API result contracts. Queued market-type pair runs also
send a pair-run ID and normalized execution configuration. Native builds the
existing persisted result shape, writes it to `market_type_backtest_pair_run`,
and updates the parent run status in the same transaction. That path returns
only summary and contract metadata across the FFI boundary.

Native tests cover the module at four levels: `nikaido_backtest_tests`
exercises individual process calculations; `nikaido_native_runtime_tests`
checks the complete runtime through its C ABI, including fills, costs,
slippage, and cash flows; `nikaido_backtest_api_integration_tests` sends a
multi-candle snapshot through the versioned dispatcher and verifies full
results, deterministic reruns, optional execution features, and invalid input
handling; and `nikaido_backtest_repository_tests` checks ORM query behavior
against an in-memory SQLite fixture. `nikaido_backtest_result_serializer_tests`
checks the native persisted-result JSON shape. Run all levels with:

```sh
ctest --test-dir native/build-clang23 --output-on-failure
```
