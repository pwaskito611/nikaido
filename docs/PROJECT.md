# Nikaido — Project Overview

## 1. About the Project

Nikaido is a strategy research workbench for intraday and swing ideas on CFD
and spot market data. Backtests run in an active Rust CLI service whose
built-in strategy is owned by the Rust library in root `src/` and called by
the backtest runtime for each intrabar event. Laravel provides the workbench
UI, run configuration, data management, and queue orchestration.
The workflow is designed to keep users focused on strategy design while
bringing configuration and evaluation into one place, reducing the cognitive
load of juggling separate research tools.

Nikaido supports research and evaluation, not live order execution, broker
connectivity, or trading signals. The current backtest requires a CFD contract
profile for every pair. Spot price histories can be used for price-based
research, but the engine does not model spot ownership, cash settlement, or
asset custody; see [Market support](features/market-support.md) for details.
The built-in strategy is an illustrative code example, not a recommended
trading system. Historical results are not guaranteed to predict future
performance.

The backtest runtime is implemented in Rust under `native/`; its strategy
library is in root `src/`.
Laravel remains the application foundation; Exact and Gauss are used in
Laravel application code where their APIs fit the task.

Development prioritizes correctness, maintainability, composability, and architectural simplicity. Abstractions and dependencies are introduced only when they provide tangible benefits for the project's actual needs.

## 2. Objectives

- Provide a focused workflow for researching intraday and swing strategy ideas using user-supplied CFD or spot price histories.
- Let users configure backtest assumptions in the UI and review evaluation results in the same workbench, reducing avoidable tooling and context switching.
- Make market data, timeframe selection, research context, instrument assumptions, and test configuration inspectable and repeatable.
- Evaluate historical strategy behavior while accounting for configurable transaction costs and execution assumptions.
- Provide robustness testing to measure how sensitive strategy results are to changes in parameters, assumptions, and simulation conditions.
- Separate strategy logic, backtesting processes, data access, and application interfaces through clearly defined responsibilities.
- Use explicit domain types to reduce ambiguous states and data representation errors.
- Use mathematical operations suited to domain requirements instead of reimplementing functionality that is already available.
- Ensure that features and bug fixes have relevant tests.
- Avoid overengineering, premature abstractions, and unnecessary dependencies.
- Help users assess the limitations and resilience of backtest results without treating historical performance as a guarantee of future profitability.