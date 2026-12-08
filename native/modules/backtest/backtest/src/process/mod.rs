pub mod backtest_result_serializer;
pub mod calculate_cash_flow_amount;
pub mod calculate_dynamic_slippage;
pub mod evaluate_cash_flow_eligibility;
pub mod parallel_backtest;
pub mod run_backtest_runtime;
pub mod strategy;

#[cfg(test)]
mod tests {
    #[test]
    fn registers_runtime_and_strategy_modules() {
        let _: Option<super::run_backtest_runtime::BacktestRuntimeConfig> = None;
        let _: Option<super::strategy::StrategyState> = None;
    }
}
