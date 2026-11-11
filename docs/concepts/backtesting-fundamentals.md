# Backtesting fundamentals

Nikaido's backtest is a historical simulation: it applies the strategy
currently wired into the application to stored market candles, then simulates
orders and position changes using configured execution rules. It is not a
connection to a broker and does not replay exchange-level messages or observe
live liquidity.

The engine is event-driven at the simulation level: it expands each candle to
seven ordered intrabar price points and applies relevant order, fill, exit, and
capital changes as they occur in that timeline. This does not mean the
application uses a general event bus. In shared-capital multi-pair runs, each pair is simulated
independently first, then its recorded events are replayed together by
timestamp; this is not one live-interleaved strategy. See
[the engine lifecycle](../features/backtest-engine.md#execution-lifecycle) and
[shared-capital simulation](../features/shared-capital.md).

This page explains the model behind a run. For setup and operating steps, see
[Running backtests](../user-guide/running-backtests.md). For exact processing
rules, see the [backtest engine feature page](../features/backtest-engine.md)
and [application flow](../architecture/application-flow.md).

## From candles to results

For a selected pair, timeframe, and time window, Nikaido loads the matching
stored candles in timestamp and row-ID order. It can also load up to 200
earlier candles to warm up the current moving-average strategy. It does not
resample a timeframe, synthesize missing bars, or convert timestamp zones.
Data selection details are in [Market data](../user-guide/market-data.md).

The injected Strategy produces one decision for each loaded intrabar point,
using only completed prior candles and the current point. In the current
application it delegates to a moving-average crossover with a 200-period trend
filter. A decision can request `Long`, `Short`, `None`, or
`Close`; a long/short signal includes a requested quantity, stop, and target,
and can optionally specify a limit entry. The strategy does not submit a real
order. The Backtest process interprets the decision using the ordered intrabar
path for entry, exit, fills, costs, and capital changes.

The process records decisions, one position-level order record per entry,
entry/exit fills, costs, and realized capital movements. Multiple partial
fills can belong to that one order record. The result analysis then derives
closed-trade summaries and optional post-run analyses. An open position at
the end of the data window is not automatically liquidated and has no
completed trade P&L.

```mermaid
flowchart LR
    Data["Stored candles<br/>pair + timeframe + window"] --> Strategy["Strategy decisions<br/>one per intrabar event"]
    Strategy --> Simulation["Intrabar-path execution<br/>orders, fills, exits, costs"]
    Simulation --> Records["Decision/order history<br/>realized capital changes"]
    Records --> Analysis["Metrics and optional<br/>post-backtest analyses"]
```

## Historical simulation is not live trading

A run is conditional on a fixed dataset, strategy implementation, initial
capital, schedule, and execution configuration. If these inputs and ordering
are unchanged, a single-pair simulation is deterministic. That does not make
the simulated fills equivalent to live fills:

- Candle OHLC does not reveal the true sequence of prices inside a bar. Nikaido
  uses a deterministic path: bullish `Open → Low → Midpoint → High → Close`,
  bearish `Open → High → Midpoint → Low → Close`; doji uses the bullish path.
  The first order threshold crossed on that assumed path is processed first.
- A stop or target that is reached is filled at its configured level, then
  configured slippage is applied; a gap-through fill is not reconstructed
  from tick data.
- Strategy decisions are generated as each simulated point is observed, not
  from later points in the same candle. This removes the prior close-to-open
  look-ahead pattern, but does not make the assumed OHLC path actual tick data.
- Quote prices fall back to general OHLC when unavailable. No spread is
  invented when only general OHLC is present.
- Fixed partial fills use a configured quantity ratio. The optional volume
  mode splits traded candle volume across the seven simulated points and applies
  the configured participation cap to each point; tick volume is not treated
  as traded quantity and order-book liquidity is not modeled.

These are material simulation assumptions, not implementation details to
ignore when interpreting a result. Order-level rules are described in
[Order and execution semantics](order-and-execution-semantics.md).

## Strategy, execution, and research boundary

Strategy decisions and execution assumptions are separate. The wired strategy
defines signal, stop/target, and requested size; the process defines how those
instructions are tested against historical prices. Fixed slippage, partial
fills, bid/ask selection, and configurable transaction or holding costs
affect simulated execution but do not alter the supplied candle history.
Strategy parameters and the current strategy choice are not selectable in the
Workbench; see the [strategy guide](../user-guide/strategies.md).

Market-type runs execute independent pair histories first. Shared-capital
allocation later replays their recorded events in timestamp order. It is not
one strategy observing synchronized markets while making decisions. See
[Capital and risk](capital-and-risk.md) and
[multi-pair backtesting](../features/multi-pair-backtesting.md).

## Fundamental data management

The Workbench includes a Fundamental feature for manually managing economic
or company entities and their historical indicator observations. A
fundamental entity (for example, a national economy or a company) can be
linked to one or more market pairs. This is a separate relationship from the
Market Pair feature's related-pair dependencies. These links organize stored
research data; the current native strategy input does not load Fundamental
observations or make them available to strategy code. The feature does not
provide an external data provider, financial-statement importer, economic
calendar, or strategy selector.

The schema separates:

- `fundamentals`: entity name, optional description, and category.
- `fundamental_contents`: indicator `code` and display `name`, JSON `value`,
  observation-period `datetime`, and optional publication time `released_at`.
- `fundamental_related`: the many-to-many relationship between an entity and
  market pairs.

An indicator can have multiple dated observations. A unique constraint
prevents duplicate `(fundamental_id, code, datetime)` periods. JSON values may
be scalars or objects. The Workbench stores full timestamps; month names are
only presentation.

### Release timestamps and current strategy boundary

`datetime` is the period represented by an observation; it does not mean that
the value was known to the market at that time. `released_at` records the
publication time when known. A missing release timestamp is not inferred from
the observation period. These fields help users inspect and curate the stored
dataset, but they are not currently loaded into a strategy run.

The current native strategy event contains primary-pair candle information,
completed closes, and execution context. It has no Fundamental observation
lookup API. Adding point-in-time Fundamentals to strategy decisions requires
extending the native data-loading and versioned strategy/plugin input
contracts, then testing that no value is exposed before its release time.

The current schema stores one value per indicator and observation timestamp;
it does not model source provenance, revisions, or point-in-time vintages.
When importing revised series manually, overwriting an earlier value can
erase research history. Preserve vintages in a future schema extension before
relying on revised data. Also normalize indicator units and identifiers
consistently; Nikaido does not infer them. See
[Strategies](../user-guide/strategies.md) for the actual native inputs.

The resulting statistics describe the selected historical sample under the
implemented model. They do not establish that a strategy has a durable edge,
prove that data is complete or representative, or forecast future returns.
Review data provenance, warm-up, quote coverage, costs, exposure, and
limitations before drawing conclusions.
