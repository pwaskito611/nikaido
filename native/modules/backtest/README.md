# Backtest module

This module contains native order-execution decisions: selecting intrabar
quote/fallback prices, determining limit-entry eligibility/reference prices,
protecting slipped limit fills, and resolving pending exits, stop-loss and
take-profit triggers, and strategy-close requests in precedence order.
It also prepares entry sizing by normalizing the strategy quantity to the
contract step, calculating requested risk and P/L multiplier, and checking
initial margin against current capital. It also accounts for each entry fill's
weighted average price, position size, remaining entry quantity, and risk.
These are incremental parts of the C++ backtest simulation that will replace
Laravel `SpecificPairBacktestProcess`.

Intrabar price construction, partial-fill arithmetic, dynamic slippage and
random-slippage distribution sampling/price application, exit-fill P&L/cost accounting and weighted
close price, cash-flow eligibility and signed amounts, FIFO entry-notional-day calculation,
transaction-cost calculation, traded-volume capacity validation, and
portfolio-event ordering also belong to this module. Capital adjustments for
cash flows, entry costs, and exit P&L use fixed-point money, as do accumulated
per-component trade-cost totals. FIFO exit accounting also returns the
remaining entry-lot state so Laravel need not apply native consumption
quantities itself. Transaction-cost evaluation applies configured components
to the entry or exit side and identifies newly charged per-order fees; Laravel
retains configuration mapping and charged-order state. The C ABI wrappers
validate their boundary arguments and forward work to these processes.

Adverse and favorable excursion prices are selected and compared against the
previous extrema in native code. Laravel retains observation timestamps,
domain objects, and result serialization. Distance-to-stop and distance-to-
take-profit updates are also calculated together in the native kernel; PHP
keeps quote selection and observation persistence.

Order state, partial-fill orchestration, slippage, capital updates, cash-flow
history, and result assembly still run in Laravel. The simulator supplies prepared
event prices to this module through the versioned C ABI. Continue migrating
those responsibilities here in small, parity-tested slices. Do not move data
loading, database access, or HTTP concerns into this module.
