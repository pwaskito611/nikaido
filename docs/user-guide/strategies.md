# Strategies

## Workbench and strategy selection

The Workbench provides settings for the backtest run, including pair or pair
group, timeframe, date range, capital, schedule, and execution assumptions.
Those settings do not edit the strategy's rules. The strategy is C++ code;
the native engine runs the configured strategy plugin during the backtest.

The current Workbench does not provide a strategy selector or a form for
editing strategy parameters. The built-in plugin is used by default. A
compatible plugin can be selected for the native engine with
`NIKAIDO_STRATEGY_LIBRARY`; this is an environment setting, not a per-run UI
option. The built-in strategy in [`src/main.cpp`](../../src/main.cpp) is an
illustrative example to replace or adapt for your own strategy.

## C++ strategy contract

The C++ entry point has this shape:

```cpp
std::expected<StrategyExecutionResult, StrategyError>
main(const StrategyMarketEvent& event,
     const StrategyExecutionContext& context,
     std::optional<StrategyState> previous_state);
```

The event contains the current intrabar phase, timestamp, price and available
quotes, a previous-candle observation, and completed closes for indicator
warm-up. Each candle is presented as seven ordered phases:
`open`, `low`, `mid_low`, `midpoint`, `mid_high`, `high`, and `close`. The
event stream does not expose future candles.

The execution context is a read-only snapshot for the current event. It
contains `current_capital`, `pnl_per_price_unit`, the active order/position
when one exists, the latest completed candle for each configured related pair,
and point-in-time arrays of eligible Fundamental observations, cash-flow
events, and News items. These extra datasets inform a decision; a strategy
decision still applies only to the primary pair being simulated. Order and
position state remain owned by the engine. The optional strategy state is
returned with each decision and supplied on the next event; use it for
strategy-owned rolling indicators and pending signals. Return a decision and
updated state, or an explicit `StrategyError` for invalid input or values.

The built-in example uses fast and slow EMAs (20 and 50 closes) with a 200
close trend history. It analyzes completed closes, carries a qualifying
signal to the next candle open, requests risk based on 1% of current capital,
and sets a 2R target relative to its stop distance. These are example code
rules, not UI settings or guarantees. Review the current implementation in
[`Indicators.cpp`](../../src/Strategy/Indicators.cpp) and
[`RiskSizing.cpp`](../../src/Strategy/RiskSizing.cpp) before relying on these
details.

## Plugin boundary

The standalone engine loads the strategy plugin through the versioned C ABI
declared in
[`nikaido_strategy_plugin.h`](../../native/platform/strategy/include/nikaido_strategy_plugin.h).
The version-2 plugin exports `nkb_strategy_plugin_v2` and provides state
initialization, state loading, and structured event/context evaluation
functions. The built-in ABI adapter is in
[`src/Strategy/ffi.cpp`](../../src/Strategy/ffi.cpp), with its plugin entry in
[`src/Strategy/plugin.cpp`](../../src/Strategy/plugin.cpp).

Implement strategy calculations and state in C++; keep them independent of
Laravel, HTTP, and database access. The native runtime calls the plugin within
one process for the ordered event stream. Laravel starts the native CLI for a
run; it does not call PHP strategy code once per event.

## Point-in-time context

- **Active order:** the primary pair's order/position state immediately before
     the current intrabar phase is processed. At the first event that creates an
     order, the context has no active order; subsequent events see its current
     entry/exit status and remaining position.
- **Related pairs:** one latest completed candle per configured related pair.
     A candle is exposed only after a later candle timestamp confirms that its
     interval has completed. The current forming candle is never included.
- **Fundamentals:** observations are exposed only when both the observation
     period (`datetime`) and `released_at` are no later than the event timestamp.
     An observation without `released_at` is excluded.
- **News:** an item is exposed only after both `published_at` and
     `available_at` are no later than the event timestamp. Impact-window start
     and end timestamps are provided so the strategy can decide whether an
     available assessment is active.
- **Cash flows:** events are exposed only after their announcement and
     `available_at` timestamps. Their ex-date, record date, payable date, status,
     amount, and source are context data; accounting application remains the
     engine's responsibility.

These are informational inputs for the primary pair's decision, not permission
to place orders on related pairs. All arrays are preloaded by the native
backtest repository; strategy code under `src/` performs no database queries.
Missing timestamps are not inferred. Fundamental data has no revision history,
so preserve point-in-time values and set release timestamps accurately;
overwriting an old observation can otherwise replace the value a historical
run would have seen. See [Market data](market-data.md#related-market-pair-data),
[Backtesting fundamentals](../concepts/backtesting-fundamentals.md), and
[News](news.md) for storage details.

The engine owns entry validation, order lifecycle, fill timing, quotes,
partial fills, costs, exits, and capital accounting. A strategy supplies
decisions; it does not directly create database records or execute orders.

## Build and verification

After changing C++ strategy code or a plugin, rebuild the native engine and
plugin:

```sh
php artisan nikaido:build
```

Native strategy and runtime tests can also be run directly:

```sh
cmake --build native/build-clang23 --parallel 2
ctest --test-dir native/build-clang23 --output-on-failure
```

See the [C++ strategy and research engine reference](../reference/cpp-strategy-and-research-engine.md)
for the application boundary and the [C++ coding standards](../coding-standard-cpp.md)
for native implementation rules.
