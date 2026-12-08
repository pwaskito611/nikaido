# Fluctuation stress testing

## Purpose and supported mechanism

The implemented stress test is a post-backtest price-excursion scenario over
recorded orders. It does not increase volatility across a new candle series,
move the full price path, perturb strategy parameters, change fees, or rerun
the strategy. Its parameter `x` scales an observed excursion for each closed
trade and adjusts that trade's exit outcome. Do not interpret it as a general
market stress engine.

The result request accepts optional numeric `stress_x >= 0`. The process
rejects non-finite or negative values and non-finite scaled excursions; there
is no configured upper bound on `x`. `x = 0` leaves baseline exits unchanged.

The Rust backtest runtime records adverse and favorable executable-price
extremes for open positions, plus the observations nearest configured
stop-loss and take-profit levels. Long positions use bid prices and short
positions use ask prices, with mid-price fallback when the executable quote is
unavailable. Existing backtests are not backfilled; rerun them to generate
these observations before expecting fluctuation stress to change their
results.

## Scenario construction

For each closed order with a close date, close price, and available excursion:

1. A baseline winner selects its adverse extreme, falling back to the
   observation closest to stop-loss.
2. A baseline loser or breakeven selects its favorable extreme, falling back
   to the observation closest to take-profit.
3. `excursion = abs(entryPrice - selectedExtremePrice)`.
4. `stressedDistance = x × excursion`.
5. The stressed exit is moved from the baseline close against the position:
   `stressedPrice = baselineClose - direction × stressedDistance`, where
   `direction` is `+1` for long and `-1` for short.
6. If that price reaches/passes the stop, the scenario close is the stop level
   adjusted by configured adverse slippage; otherwise the stressed price is
   used. The scenario date is the selected extreme's date when available,
   otherwise the baseline close date.

The new P&L is baseline net P&L plus
`direction × (scenarioClose - baselineClose) × filledPositionSize × pnlMultiplier`.
Existing baseline costs are not recomputed for the changed exit date or price.
The strategy, entry, quantity, and data path remain unchanged. Non-closed
orders and closed orders without usable excursion values are not given an
invented new outcome.

This mechanism uses an adverse move derived from this trade's recorded
extremes. It is not an independently sampled adverse price shock and not
equivalent to increasing volatility: volatility would alter the path and
potentially entry/exit triggers, which this analysis does not do.

## Spread stress testing

Spread stress is a separate post-backtest execution sensitivity. Submit a
finite, non-negative `spread_addition_pips` value to add a fixed spread width
to the stored quote observations. The width is split evenly: bid is reduced by
half and ask is increased by half. Pair pip size follows the existing FX
convention (0.0001, or 0.01 for JPY quotes).

For new runs, the runtime stores a compact per-position spread summary:
quantity-weighted spread at actual entry fills, minimum and maximum observed
spread while the position is open, and quote-availability status. Spread
stress uses that summary rather than retaining every `none` decision or
reconstructing a quote series. Older persisted runs can still use their
recorded intrabar quote decisions. The report also includes added entry/exit
cost and whether the widened adverse quote reaches the stop-loss. The stop
check uses the recorded adverse executable price (bid-side for longs,
ask-side for shorts); it does not construct a new candle path or rerun the
strategy.

`synthetic_spread=1` allows evaluation when quote observations are absent. In
that case the baseline spread is treated as zero and the configured addition is
used as the synthetic spread; OHLC price extremes do not supply a synthetic
bid/ask width. With observed quotes, the same addition widens the observed
spread. Without quote observations or synthetic mode, the form reports a
validation error. Failed and portfolio-rejected entries are excluded.

Spread stress is incremental to the stored baseline: original entry/exit
quotes, slippage, and trade costs are not applied a second time. This is a
fixed-width scenario, not a reconstruction of changing market liquidity, and
P/L remains in each pair's reported quote/account units without FX conversion.
On persisted pair and overall pages, the evaluation pipeline loads normalized
results before sending prepared result data to the spread-stress service; that
service does not query the database. Overall evaluation includes orders from
all successful pair runs and retains each order's pair identity, so spread
stress evaluates and attributes trades using that pair's pip size. The overall
page omits per-candle decisions, but new runs' compact spread summaries still
support this calculation. Older results without summaries can fall back to
their stored quote decisions. Session-only results use native in-memory
evaluation operations. Laravel validates inputs and maps the returned summary
and trade rows; it does not calculate the stress scenario in PHP. The
persisted overall result-page operation has a 16 MiB source-data guard, but
that limit is not a spread-stress response cap. Native response buffers grow
when required to preserve returned trade details.

## Output metrics and edge behavior

The analysis returns baseline and scenario net profit, expectancy (net profit
/ closed trades, zero for none), profit factor, maximum realized drawdown
amount, closed-trade and exit counts, and exit/profitability frequencies.
Profit factor is gross positive net P&L divided by absolute gross negative
net P&L. With gross losses, the ratio is returned. With no gross losses and
positive gross profits, the stress metric is absent (`null`) rather than
infinity; with neither gains nor losses it is `0`. Frequencies use closed
trades as the denominator, except stress-exit profitability frequencies,
which use the number of stress exits; a zero denominator yields 0%.

Trade statuses rejected by shared-capital allocation are excluded before
analysis. Results rely on the recorded excursion source and date; incomplete
quote or OHLC data can affect those observations. The scenario does not
recalculate per-order fees, financing, capital allocation, or subsequent
strategy decisions. It explores only the stated scalar scenario and does not
cover all possible market conditions.

## Verification and related documentation

Behavior is covered by
[`FluctuationStressTestDomainTest`](../../laravel/tests/Unit/Engine/Domain/FluctuationStressTestDomainTest.php)
and
[`StressTestMetricsTest`](../../laravel/tests/Unit/Engine/Domain/StressTestMetricsTest.php).
These Laravel tests cover request/data contracts; native stress calculations
are executed through the versioned evaluation API and included in the native
build/test suite.
Related: [robustness analysis](robustness-analysis.md),
[performance metrics](performance-metrics.md), and
[Interpreting results](../user-guide/interpreting-results.md).
