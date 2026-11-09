# Backtest module

This module contains the first native order-execution decision: selecting an
exit reason and reference price for stop-loss, take-profit, or market exits.
It also prepares entry sizing by normalizing the strategy quantity to the
contract step, calculating requested risk and P/L multiplier, and checking
initial margin against current capital. These are incremental parts of the C++
backtest simulation that will replace Laravel `SpecificPairBacktestProcess`.

Intrabar price construction, partial-fill arithmetic, dynamic-slippage
calculation and price application, fixed-point gross exit-fill P&L, transaction-cost
calculation, traded-volume capacity validation, and portfolio-event ordering
also belong to this module. The C ABI wrappers validate their boundary
arguments and forward work to these processes.

Order state, partial-fill orchestration, slippage, capital updates, cash flows,
and result assembly still run in Laravel. The simulator supplies prepared
event prices to this module through the versioned C ABI. Continue migrating
those responsibilities here in small, parity-tested slices. Do not move data
loading, database access, or HTTP concerns into this module.
