# Backtest module

This module contains native order-execution decisions: selecting intrabar
quote/fallback prices, determining limit-entry eligibility/reference prices,
protecting slipped limit fills, and resolving pending exits, stop-loss and
take-profit triggers, and strategy-close requests in precedence order.
It also prepares entry sizing by normalizing the strategy quantity to the
contract step, calculating requested risk and P/L multiplier, and checking
initial margin against current capital. It also accounts for each entry fill's
weighted average price, position size, remaining entry quantity, and risk.
`BacktestAction` composes these processes into a one-shot built-in-strategy
runtime. `nikaido_execute` dispatches the versioned `backtest/run` request to
that Action. It owns intrabar iteration, entry/exit order state, position
accounting, partial fills, capital updates, costs, slippage, and cash-flow
application for a complete candle snapshot. The single-pair Laravel Action
does not pass strategy callbacks or related-pair, news, or fundamental data;
the built-in C++ strategy has no dependency on those datasets.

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

The output is a typed C ABI payload containing one decision row per intrabar
event, order rows, entry/exit fill rows, cash-flow rows, and aggregate capital
and P&L totals. Laravel remains responsible for loading/preparing snapshots
and mapping those rows into application contracts. Do not move data loading,
database access, or HTTP concerns into this module.
