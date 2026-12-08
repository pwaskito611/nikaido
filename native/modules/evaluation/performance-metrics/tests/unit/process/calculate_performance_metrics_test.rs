use performance_metrics::kernel::config_input_parser::{Movement, PerformanceMetricsInput, Trade};
use performance_metrics::process::calculate_performance_metrics::{
    MetricsError, calculate_performance_metrics,
};

#[test]
fn calculates_closed_trade_factor_and_time_ordered_drawdowns() {
    let input = PerformanceMetricsInput {
        initial_capital: 100.0,
        trades: vec![
            trade(20.0, true, true, false),
            trade(-5.0, true, true, false),
            trade(30.0, true, true, true),
            trade(-2.0, true, false, false),
        ],
        movements: vec![
            movement(2, 0, 0, 90.0, false),
            movement(1, 0, 0, 120.0, false),
            movement(3, 0, 0, 108.0, false),
            movement(4, 0, 0, 10.0, true),
        ],
    };

    let result = calculate_performance_metrics(&input);

    assert!(matches!(result, Ok(metrics)
        if metrics.has_profit_factor
            && metrics.profit_factor == Some(4.0)
            && metrics.closed_trade_count == 2
            && metrics.average_drawdown_percent == 17.5
            && metrics.maximum_drawdown_percent == 25.0
            && metrics.median_drawdown_percent == 17.5));
}

#[test]
fn represents_an_unbounded_profit_factor_without_a_json_infinity() {
    let input = PerformanceMetricsInput {
        initial_capital: 100.0,
        trades: vec![trade(5.0, true, true, false)],
        movements: Vec::new(),
    };

    let result = calculate_performance_metrics(&input);

    assert!(matches!(result, Ok(metrics)
        if metrics.has_profit_factor
            && metrics.profit_factor.is_none()
            && metrics.closed_trade_count == 1));
}

#[test]
fn reports_no_profit_factor_when_closed_trades_have_zero_profit_loss() {
    let input = PerformanceMetricsInput {
        initial_capital: 100.0,
        trades: vec![trade(0.0, true, true, false)],
        movements: Vec::new(),
    };

    let result = calculate_performance_metrics(&input);

    assert!(matches!(result, Ok(metrics)
        if !metrics.has_profit_factor
            && metrics.profit_factor.is_none()
            && metrics.closed_trade_count == 1));
}

#[test]
fn rejects_non_finite_values_that_reach_the_process() {
    let input = PerformanceMetricsInput {
        initial_capital: 100.0,
        trades: vec![trade(f64::NAN, true, true, false)],
        movements: Vec::new(),
    };

    assert_eq!(
        calculate_performance_metrics(&input),
        Err(MetricsError::InvalidTrade)
    );
}

fn trade(profit_loss: f64, has_profit_loss: bool, is_closed: bool, rejected: bool) -> Trade {
    Trade {
        profit_loss,
        has_profit_loss,
        is_closed,
        portfolio_entry_rejected: rejected,
    }
}

fn movement(
    timestamp_micros: i64,
    order_index: u64,
    fill_index: u64,
    capital_after: f64,
    rejected: bool,
) -> Movement {
    Movement {
        timestamp_micros,
        order_index,
        fill_index,
        capital_after,
        portfolio_entry_rejected: rejected,
    }
}
