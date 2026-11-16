# C++ Strategy and Research Engine

Nikaido's strategy, backtest simulation, and evaluation calculations run in
the C++23 native engine. Laravel remains responsible for the web application:
the Workbench UI, configuration validation, persistence, queue orchestration,
and presentation. This is a C++ research core behind an application boundary,
not a PHP strategy implementation and not a claim that the entire product is
written in C++.

## Responsibilities

- `src/` contains the built-in strategy implementation and its C++ domain
  types.
- `native/modules/backtest/` loads the required market-data snapshot and owns
  intrabar iteration, strategy calls, orders, fills, capital, and persisted
  pair results.
- `native/modules/evaluation/` owns persisted and session evaluation pages,
  performance metrics, Monte Carlo, and stress calculations.
- `native/engine/` implements the standalone JSON CLI. The engine invokes the
  versioned C API internally; Laravel starts the executable and exchanges
  versioned JSON through a private configuration file.
- `laravel/` owns the workbench, run settings, database schema, background
  queue, and result presentation. It does not execute strategy callbacks or
  simulation loops in PHP.

## Strategy contract

[`src/main.cpp`](../../src/main.cpp) is the built-in strategy example. The
native runtime loads a strategy plugin and calls its C ABI for each ordered
intrabar event in the same native process. The Workbench currently configures
backtest assumptions but does not provide a strategy selector or a form for
editing strategy rules.

The C++ strategy entry receives:

- `StrategyMarketEvent`: phase, timestamp, current price/quotes, the prior
  candle observation, and completed closes used for warm-up.
- `StrategyExecutionContext`: current capital, P&L per price unit, the active
  primary-pair order/position, completed related-pair candles, and point-in-time
  Fundamental, cash-flow, and News arrays.
- Optional `StrategyState`: the strategy's state from the previous event.

It returns a `StrategyDecision` and updated state, or a `StrategyError`. The
decision can include a signal, stop-loss, take-profit, and quantity. The engine
continues to own order validation, fills, costs, and position accounting.
Related-pair candles, Fundamentals, and News are not currently passed to the
strategy plugin.

The plugin ABI is declared in
[`nikaido_strategy_plugin.h`](../../native/platform/strategy/include/nikaido_strategy_plugin.h).
The plugin exports `nkb_strategy_plugin_v1` and supplies state initialization,
state loading, and evaluation functions. The built-in plugin is the default;
`NIKAIDO_STRATEGY_LIBRARY` can point the engine to another ABI-compatible
library. This environment setting is not a Workbench strategy selector.

## Run and build boundary

For a persisted backtest, Laravel validates the UI input, creates the run and
pair-run records, and dispatches a queue job. The native CLI loads the
resolved database input, executes the selected plugin and backtest, then
stores the serialized result. Evaluation requests use the native evaluation
module to load and analyze persisted results; Laravel maps bounded summaries
and rows into the result page.

Build the native engine from the repository root:

```sh
php artisan nikaido:build
```

The build requires CMake and Clang 23 or newer. To build and test native code
directly:

```sh
cmake --build native/build-clang23 --parallel 2
ctest --test-dir native/build-clang23 --output-on-failure
```

Follow the [C++ coding standards](../coding-standard-cpp.md) for strategy,
native module, plugin ABI, numerical, and test changes. For user-facing run
configuration, see [Running backtests](../user-guide/running-backtests.md).