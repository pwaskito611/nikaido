# Strategies

## What is currently wired into the backtest

The Workbench does not currently offer a strategy selector, plugin registry,
discovery mechanism, or strategy-parameter form. The single-pair backtest
passes a complete input snapshot to the native runtime once; C++ evaluates the
built-in strategy and runs the full simulation. Laravel does not run a
per-event strategy callback or PHP simulation fallback. The current strategy
parameters are code constants, not per-run settings:

- Fast EMA: 20 closes
- Slow EMA: 50 closes
- Trend moving average: 200 closes
- Target distance: 2 times the entry-to-stop distance
- Requested risk: 1% of the context's current capital

The run loads up to 200 candles before the selected start date as indicator
warm-up. Each loaded candle becomes seven ordered intrabar events. The backtest
only records events in the requested window, while each Strategy event carries
the completed candles before its current candle as history.

## Execution flow and decision contract

The native runtime processes an ordered stream of
[`StrategyMarketEvent`](../../laravel/app/Platform/Strategy/Contracts/Models/StrategyMarketEvent.php)
objects and a
[`StrategyExecutionContext`](../../laravel/app/Platform/Strategy/Contracts/Models/StrategyExecutionContext.php).
Within the one-shot C++ call, it evaluates each event and updates strategy,
order, and capital state without returning to PHP. The per-event strategy
boundary types describe the decision contract; the Workbench does not make an
FFI call for each event.
Each event has `previousCandles` (`Vec<MarketPrice>`) and a `currentBar`
([`IntrabarPricePoint`](../../laravel/app/Platform/Strategy/Contracts/Models/IntrabarPricePoint.php)) with
timestamp, phase, current price, optional bid/ask, simulated segment volume,
cumulative volume, and volume type. A bullish path is `Open → Low → MidLow →
Midpoint → MidHigh → High → Close`; a bearish candle reverses the extremes:
`Open → High → MidHigh → Midpoint → MidLow → Low → Close`.
The C++ strategy entry receives only the current event, its run context, and
its explicit prior state. It cannot access later events and produces one
[`StrategyDecision`](../../laravel/app/Platform/Strategy/Contracts/Models/StrategyDecision.php)
and updated state within the native runtime. Strategy calculations happen in
native code.

The moving-average-cross strategy is implemented in C++ for the normal
backtest path. When changing it, update the native strategy, its C ABI tests,
and adapter tests. Preserve the single-event strategy contract: it emits
`None` unless `currentBar->phase` is `Open`; it may still update strategy state
at later phases.

The optional `$state` argument is a checkpoint for the strategy's own
calculation. It contains the fast and slow EMA, rolling completed closes,
whether candle history has been initialized, a signal waiting for the next
candle's open, and timestamps used to prevent duplicate close processing. It
is not the engine's order/position state;
`StrategyExecutionContext` remains the source for run context such as current
capital.

The one-shot runtime owns strategy state for the duration of a run. It does
not transfer strategy state back and forth across an FFI boundary or checkpoint
state between separate runs. A new run initializes from its candle history.

The native strategy represents prices, quantities, money, and rolling closes
as fixed-point `int64_t` values at scale `1e8`, with half-away-from-zero
quantization. FFI boundary values are converted to and from that fixed-point
representation. Position-risk calculations are part of the native strategy
step. Volume is divided equally across the seven simulated points; its sum
remains the source candle's volume. This is an assumption, not observed
tick-by-tick volume.

The signal is a `StrategySignal` enum: `Long`, `Short`, `None`, or `Close`.
An entry (`Long` or `Short`) must supply a positive quantity and both a stop
and a take-profit price. A non-null `limitPrice` requests a limit entry; if it
is null, the entry is a market entry. `None` does not request an action.
`Close` asks the engine to close an existing position; it does not create a
short position by itself. The engine owns fill timing, quote selection,
partial-fill behavior, costs, order history, and P&L.

The PHP `StrategyExecutionContext` contract describes data available to
PHP-side strategy adapters; it is not constructed or sent by the current
single-pair Workbench Action. The native runtime receives the primary candle
snapshot, contract and execution configuration, and optional cash flows. Its
one-shot input does not include related-pair candles, fundamentals, or news.
The context contract's fields are:

| Context value | Meaning |
|---|---|
| `currentCapital` | Starts at the run's initial capital. The engine updates it after each intrabar event, so later decisions can size against the current simulated capital. |
| `quantityUnit` | The primary pair's unit: `units`, `contract`, or `lot`. |
| `quantityMultiplier` | `1` for `units`; otherwise the primary pair's configured contract size. |
| `pnlPerPriceUnit` | USD P/L for a one-price-unit move and one strategy quantity, derived from `tick_value / tick_size`. |
| `primaryMarketPairId` | ID of the pair whose candles drive decisions. |
| `primaryMarketPairSymbol` | Primary pair symbol in `BASE/QUOTE` form. |
| `primaryTimeframeTypeId` | Timeframe ID selected for the primary backtest candles. |
| `relatedMarketPairs` | Map of explicitly related pair series, keyed by related market-pair ID. |
| `fundamentals()` | Collection of Fundamental entities linked directly to the primary pair, keyed by Fundamental ID. |
| `cashFlows()` | When enabled for the run, per-pair cash-flow events, filtered by `available_at` through `availableAt($knownAt)`. |
| `news()` | Pair-specific news and impact assessments, filtered by `available_at` through `availableAt($knownAt)` or by their configured impact window through `impactActiveAt($knownAt)`. |

The context does not carry every backtest setting. Date range, active schedule,
slippage, partial-fill rules, trade costs, and execution behavior remain owned
by the backtest engine. Related series are represented by a
[`RelatedMarketPairData`](../../laravel/app/Platform/Strategy/Contracts/Models/RelatedMarketPairData.php)
with `marketPairId`, `base`, `quote`, `timeframeTypeId`,
`candlesByTimestamp`, and `candleAt($timestamp)`. The map key is the related
market pair ID, not its symbol or timeframe. A pair configured at another
timeframe can include the primary pair ID as a related series. For example:

```php
$gbpUsd = $context->relatedMarketPairs[$relatedPairId] ?? null;
$alignedGbpUsdCandle = $gbpUsd?->candleAt($event->current->timestamp);
```

For an example configuration, a backtest can use EUR/GBP at 1h as its primary
series while the Market Pair form configures EUR/GBP at 1d and GBP/USD at 1d
as related series. The corresponding 1d candles can be retrieved separately:

```php
$eurGbpDaily = $context->relatedMarketPairs[$eurGbpPairId] ?? null;
$gbpUsdDaily = $context->relatedMarketPairs[$gbpUsdPairId] ?? null;

$eurGbpDailyCandle = $eurGbpDaily?->candleAt($event->current->timestamp);
$gbpUsdDailyCandle = $gbpUsdDaily?->candleAt($event->current->timestamp);
```

`candleAt()` returns `null` when that pair has no observation at the requested
timestamp. It never substitutes the nearest candle. Each related series
contains its configured timeframe's candles within the backtest range plus
up to 200 preceding warm-up candles, and retains each candle's own timestamp.
A null related timeframe uses the primary backtest timeframe.

Related pairs are directional data dependencies only; their candles do not
produce additional strategy decisions or orders. The primary pair's seven
intrabar events per candle determine the number and order of decisions. The engine applies the pair's quantity step and minimum, and rejects entries
whose initial margin exceeds available USD capital. It does not impose a
maintenance-margin, forced-liquidation, or independent maximum-position rule.
Market-type runs process each pair independently, then optionally synchronize
risk and initial-margin allocation across pair results.

The context makes related data available; it does not automatically combine,
align, or apply that data to strategy decisions. The built-in strategy updates
its moving averages only at `Close`, then holds a qualifying signal for the
next candle's `Open`. It returns `None` at the intermediate phases. The current
native strategy ABI does not marshal related candles, fundamentals, or news;
adding decisions based on those sources requires extending the C++ input
contract and the PHP FFI adapter. Each pair can be configured
with one related timeframe; related data is never forward-filled or resampled.
See [Market data](market-data.md#related-market-pair-data) for configuration
and data-loading behavior.

## Fundamental observations

The context also exposes preloaded, point-in-time fundamental observations
through `fundamentals()`. A Fundamental must be linked to the primary pair in
the Fundamental form; linking it only to one of the primary pair's related
pairs does not include it in this context. Each included entity is keyed by
its Fundamental ID. Observations without a `released_at` timestamp are
retained in the Workbench but are not passed into strategy data. At each
decision, use the primary candle's timestamp as the knowledge boundary:

```php
$economy = $context->fundamentals()->get($fundamentalId);
$latestCpi = $economy?->latestAvailable('CPI', $event->current->timestamp);
$cpiForPeriod = $economy?->valueAt(
    'CPI',
    new DateTimeImmutable('2026-08-01'),
    $event->current->timestamp,
);
```

Related candles and Fundamental observations are independent inputs. This
example reads an exact-time related candle and the latest CPI observation
that was publicly released by the current primary candle:

```php
$relatedSeries = $context->relatedMarketPairs[$relatedPairId] ?? null;
$relatedCandle = $relatedSeries?->candleAt($event->current->timestamp);

$economy = $context->fundamentals()->get($fundamentalId);
$cpi = $economy?->latestAvailable('CPI', $event->current->timestamp);
$cpiValue = $cpi?->value;
```

Either lookup can be absent. Handle `null` explicitly; neither related prices
nor fundamental values are filled, interpolated, or inferred for the
strategy.

`observations($code, $knownAt)` returns the eligible observations loaded for
the backtest range for one indicator, including the latest prior observation
period before that range. `latestAvailable()` returns the latest observation
period released
by `$knownAt`; `valueAt()` matches an exact observation timestamp, and
`has()` checks whether any eligible observation exists. A missing entity or
value stays missing: there is no interpolation, forward-fill, or fallback
from period date to release date. The relevant linked observations are loaded
before replay, so these lookups do not issue database queries per candle. The
fundamental schema does not yet retain data revisions or provider provenance;
avoid overwriting revised historical values if point-in-time vintages matter.
See [Backtesting fundamentals](../concepts/backtesting-fundamentals.md) for
the release-time policy and schema details.

## News

News is linked to a market pair through an impact assessment. The backtest
preloads the primary pair's linked news; no database query is made from the
strategy. Use the candle timestamp as the knowledge boundary:

```php
$availableNews = $context->news()->availableAt($event->current->timestamp);
$activeImpacts = $context->news()->impactActiveAt($event->current->timestamp);

foreach ($activeImpacts as $item) {
    $directionalImpact = $item->impactScore; // -1 bearish, 0 neutral/unknown, +1 bullish
}
```

`available_at` is the earliest time a strategy can see an article and cannot
precede `published_at`. The impact window starts at
`published_at + impactLagSeconds` and ends after `impactDurationSeconds`, but
is not exposed as active before `available_at`. The loader includes articles
published before the requested backtest range when their impact windows
overlap the range. Impact scores and confidence are annotations only: the
engine does not automatically alter orders or P/L based on them. See the
[News user guide](news.md) for manual management and API import.

## Application data and tests

For a single-pair application backtest, Laravel loads the required snapshot
before the native runtime starts: warm-up and in-range candles, the pair's
contract specification, execution settings, and optional cash flows. The
runtime generates intrabar events, evaluates the built-in strategy, simulates
execution, and returns completed results in one call. Strategy code does not
query Eloquent models or repositories.

| Workbench setting | Data supplied to the strategy |
|---|---|
| Selected primary pair, timeframe, and range | Chronological primary `StrategyMarketEvent` values; each event exposes up to 200 earlier warm-up candles in `previousCandles`. |
| Primary pair's candles | Warm-up and in-range candles for the selected timeframe, passed in the initial native request. |
| Pair contract and execution options | Contract specification, schedule, costs, slippage, and fill settings, passed in the initial native request. |
| Optional cash flows | Bulk-loaded cash-flow events when enabled, passed in the initial native request. |

Related-pair, fundamental, and news data are not loaded for this single-pair
runtime. Supporting strategy decisions based on those sources would require
extending the versioned native input contract and its Laravel marshaling.

Test strategy rules in `native/platform/ffi/tests/` through the C ABI, and
test event/state conversion in the Laravel native adapter tests. No database
setup is needed for either kind of unit test. A missing or non-finite close in
completed history is rejected by the native kernel, and fewer than 200 closes
produce `None` decisions with the current strategy.

## Performance and native acceleration

The built-in strategy and complete backtest lifecycle run in C++23 through a
single versioned FFI API call. PHP marshals the initial snapshot and maps the
completed result; no per-event FFI transitions occur in the backtest lifecycle.

Continue checking end-to-end runtime and memory, including conversion and copy
costs. Cover candle ordering, warm-up behavior, decisions, execution, and
result mapping in native and Laravel tests. Plan for building and shipping the
library, the PHP FFI extension, and the `ffi.enable` restrictions of the
target SAPI.
See [C++ and PHP FFI for research and production](../reference/php-research-ecosystem.md#c-mathematical-ecosystem-and-php-ffi-for-research-and-production)
for the integration, safety, and deployment trade-offs.

## Modifying and testing strategy behavior

There is no public strategy interface to implement and no UI setting that
selects a different class. To change what application backtests execute,
update the native strategy implementation and add tests around the decision
rules and one-shot backtest runtime. Do not assume that adding a new class or
setting an environment variable will register it.

Test the native strategy with ordered candle fixtures. Test at least:

- warm-up lengths below and at the indicator periods;
- long and short crossings and the trend filter;
- stop/target orientation and quantity under each quantity unit;
- `None` and `Close` signals;
- malformed or missing close values;
- one decision for every input intrabar event.

Laravel adapter tests cover the FFI contract and state handoff; feature tests
exercise how decisions become historical orders. Run the relevant native and
Backtest tests using the project's
[test instructions](../getting-started/running-tests.md).

## Important behavior and limitations

- Signals are computed at candle `Close`, and the example strategy emits an
  entry at the next candle's `Open`. Other custom strategies can still create
  look-ahead bias if they use unfinished candle values.
- Strategy-defined risk is a sizing request, not a guarantee of realized loss.
  Slippage, gaps, partial fills, transaction costs, and execution rules can
  change actual outcomes.
- Strategy parameters and position-sizing rules are currently fixed in code.
  A backtest form cannot override the moving-average periods or risk fraction.
- The engine permits one active order/position at a time for a single pair.
  Market-type runs can have positions in different pairs.
- Keep candles sorted by timestamp and use a consistent timestamp convention.
  See [Market data](market-data.md) for selection and time assumptions.
