# Metrics and results

This page documents the result structures exposed by the current single-pair
API and persisted Workbench runs. It complements
[Performance metrics](../features/performance-metrics.md), which is the
canonical reference for metric formulas and edge cases.
The request and persistence paths that produce these structures are shown in
[Application flows](../architecture/application-flow.md).

## In-memory result

The native engine returns a JSON result object containing the decision list,
order history, capital values, pair-sizing metadata, and execution settings.
Laravel passes that result through as an array; it does not wrap it in a
separate PHP result DTO. The HTTP response schema is documented below.

## Specific-pair JSON API

`POST /api/engine/specific-pair-test` returns Laravel's resource-collection
envelope. `data` is a list of decision records. Each decision contains:

| Field | JSON type | Meaning |
|---|---|---|
| `candle` | object | Serialized `MarketPrice` attributes for the decision's candle. Price columns are decimal-cast values; nullable quote/general price fields may be `null`. |
| `result` | boolean | Whether the decision resulted in an entry. |
| `signal` | string | Strategy signal value (`long`, `short`, `none`, or `close`). |
| `quantity` | number, string, or `null` | Strategy quantity when present. |
| `quantity_unit` | string | `units`, `contract`, or `lot`. |
| `stop_loss`, `take_profit` | number or `null` | Decision price levels. |
| `entry_order_status` | string or `null` | Entry state recorded for the decision. |
| `entry_limit_price` | number or `null` | Requested limit price, if any. |

The JSON object also includes these root-level fields:

| Field | JSON type | Meaning |
|---|---|---|
| `order_history` | array of objects | Serialized position-level orders and their fills. |
| `initial_capital`, `ending_capital` | number | Capital values for the simulation. |
| `quantity_unit` | string | Pair quantity unit. |
| `units_per_lot`, `quantity_multiplier` | number | Pair sizing multipliers. |
| `execution_config` | object | Slippage settings (`slippage_enabled`, `slippage_mode`, `slippage_direction`, `slippage_unit`, `fixed_slippage`, legacy `slippage_pips`, nullable `slippage_pip_size`, dynamic factors/cap, random bounds/distribution/seed), partial-fill settings, and `trade_costs`. |

Within `execution_config.trade_costs`, `enabled` is a boolean and `components`
contains `commission`, `exchange_fee`, `clearing_fee`, `regulatory_fee`,
`transaction_tax`, `borrow_fee`, and `financing_fee`. Each maps to an object
containing boolean `enabled`, string `method`, numeric `rate`, and string
`applies_to`.

An order-history object includes identity and signal, `open_date` and nullable
`close_date`, entry/exit statuses, requested/filled/remaining quantities,
aggregate fill ratios, entry/exit prices and price sources, stop/target and
close reason, price-extreme observations, risk and quantity fields,
remaining/cancelled/closed quantities, entry/exit fill lists, gross and net
realized P&L, cost totals, capital at open, nullable completed `profit_loss`,
and nullable `capital_after_close`. Each fill includes its requested quantity,
executed quantity, remaining quantity, fill ratio, status, execution price,
timestamp, and source.

Volume-mode settings are stored alongside fixed-mode settings. The
`max_participation_rate` is a decimal from zero through one;
`volume_source` currently supports explicitly marked traded candle volume,
and `execution_volume_period` is the candle at the selected timeframe.

The API response is a simulation result, not a persisted backtest resource.
It does not include the ordinary analysis metrics listed below.

## Workbench and persisted result shapes

Workbench single-pair and market-type runs are persisted in the same parent-run
and pair-run tables. A single-pair run creates one pair-run; a market-type run
creates one row per eligible pair. The transient result returned by the backtest
service has the same keys as the in-memory result above; it is not stored on the
pair-run row.

The parent run stores its input `configuration`, status/timing, and pair count.
Each pair-run row stores status, timing, and an optional failure message; it has
no result JSON column. Result rows are stored in the normalized summary, order,
fill, observation, trade-cost, decision, and cash-flow tables. Evaluation
services reconstruct temporary result values from those tables when needed.
JSON remains the CLI and HTTP transport format, not a persisted pair-run result.
For shared-capital runs, the combined overall result can add pair and
portfolio-allocation data; see
[Shared capital](../features/shared-capital.md) and
[Multi-pair backtesting](../features/multi-pair-backtesting.md).

The Workbench evaluation page analyzes either the session result or persisted
pair result(s) through the native engine when the page is requested; stress and
Monte Carlo outputs are optional analysis results rather than fields in the
original single-pair API response. See
[Robustness analysis](../features/robustness-analysis.md).

## Workbench analysis values

The results controller passes these values to its Blade view:

| View value | PHP type | Notes |
|---|---|---|
| `profitFactor` | `?float` | May be positive infinity for gains with no losses in ordinary analysis; empty/zero cases are described in the metrics reference. |
| `closedTradeCount` | `int` | Count of closed position-level trades included in the analysis. |
| `averageDrawdownPercent`, `maximumDrawdownPercent`, `medianDrawdownPercent` | `float` | Realized-event drawdown percentages, not mark-to-market equity drawdowns. |
| `clusterAnalysis` | object/array | `orders`, `closed`, `wins`, `losses`, `net_profit_loss`, `win_rate`, `capital_start`, and `capital_end`. |
| `capitalChart` | object/array | `points` (serialized chart points), `minimum`, `maximum`, `start`, and `end`. |
| `stressTest` | object/array or `null` | Optional fluctuation-stress baseline/scenario output. |
| `monteCarlo` | object/array or `null` | Optional sampled trade-sequence output. |

The view also receives the result array, presented order list, paginated
orders and decisions, cluster selection, and page-navigation metadata. The
native evaluation actions request 10 rows per page. Stress and Monte Carlo structures are
defined by their corresponding feature pages; this page does not duplicate
their formulas.

## Metric definitions and tests

See [Performance metrics](../features/performance-metrics.md) for formulas,
units, and edge cases. Result construction and analysis are covered by
[`ConfiguredPairBacktestResult`](../../laravel/app/Feature/Backtest/Data/ConfiguredPairBacktestResult.php),
[`NativeEngine`](../../laravel/app/Platform/Native/NativeEngine.php) and
[`RunSpecificPairBacktestAction`](../../laravel/app/Feature/Backtest/Action/RunSpecificPairBacktestAction.php),
[`EvaluationController`](../../laravel/app/Feature/Evaluation/Controller/EvaluationController.php),
and focused tests including
[`SpecificPairTestRequestTest`](../../laravel/tests/Feature/SpecificPairTestRequestTest.php).
