#include "modules/evaluation/Process/MonteCarlo.hpp"
#include "modules/evaluation/Process/FluctuationStressMetrics.hpp"
#include "modules/evaluation/Process/PerformanceMetrics.hpp"
#include "modules/evaluation/Process/SpreadStress.hpp"

#include <iguana/json_reader.hpp>

#include <cassert>
#include <cmath>
#include <limits>
#include <string>

int main() {
  const double profit_loss[]{10.0, -20.0};
  NkbMonteCarloResult results[2]{};

  const auto status = nikaido::evaluation::monte_carlo(
      profit_loss, nullptr, 2, 2, 2, NKB_MONTE_CARLO_SHUFFLE,
      NKB_MONTE_CARLO_FIXED_PL, 100.0, 43, results);
  assert(status == NKB_STATUS_OK);
  assert(results[0].final_equity == 90.0);
  assert(results[0].maximum_drawdown_amount >= 20.0);

  const auto invalid = nikaido::evaluation::monte_carlo(
      profit_loss, nullptr, 2, 2, 1, NKB_MONTE_CARLO_SHUFFLE,
      NKB_MONTE_CARLO_FIXED_PL, 100.0, 43, results);
  assert(invalid == NKB_STATUS_INVALID_ARGUMENT);

  const double non_finite_profit_loss[]{
      std::numeric_limits<double>::quiet_NaN(), -20.0};
  const auto invalid_value = nikaido::evaluation::monte_carlo(
      non_finite_profit_loss, nullptr, 2, 2, 2, NKB_MONTE_CARLO_SHUFFLE,
      NKB_MONTE_CARLO_FIXED_PL, 100.0, 43, results);
  assert(invalid_value == NKB_STATUS_INVALID_VALUE);

  const NkbEvaluationMetricsTrade trades[]{
      {.profit_loss = 100.0,
       .has_profit_loss = 1,
       .is_closed = 1,
       .portfolio_entry_rejected = 0},
      {.profit_loss = -55.0,
       .has_profit_loss = 1,
       .is_closed = 1,
       .portfolio_entry_rejected = 0},
      {.profit_loss = -110.0,
       .has_profit_loss = 1,
       .is_closed = 1,
       .portfolio_entry_rejected = 0},
      {.profit_loss = 55.0,
       .has_profit_loss = 1,
       .is_closed = 1,
       .portfolio_entry_rejected = 0},
      {.profit_loss = 1000.0,
       .has_profit_loss = 1,
       .is_closed = 1,
       .portfolio_entry_rejected = 1},
  };
  const NkbEvaluationMetricsMovement movements[]{
      {.timestamp_micros = 4,
       .order_index = 3,
       .fill_index = 0,
       .capital_after = 990.0,
       .portfolio_entry_rejected = 0},
      {.timestamp_micros = 1,
       .order_index = 0,
       .fill_index = 0,
       .capital_after = 1100.0,
       .portfolio_entry_rejected = 0},
      {.timestamp_micros = 2,
       .order_index = 1,
       .fill_index = 0,
       .capital_after = 1045.0,
       .portfolio_entry_rejected = 0},
      {.timestamp_micros = 3,
       .order_index = 2,
       .fill_index = 0,
       .capital_after = 935.0,
       .portfolio_entry_rejected = 0},
      {.timestamp_micros = 5,
       .order_index = 4,
       .fill_index = 0,
       .capital_after = 100.0,
       .portfolio_entry_rejected = 1},
  };
  const NkbEvaluationMetricsInput metrics_input{
      .trades = trades,
      .trade_count = 5,
      .movements = movements,
      .movement_count = 5,
      .initial_capital = 1000.0,
  };
  NkbEvaluationMetricsOutput metrics_output{};
  assert(nikaido::evaluation::calculate_performance_metrics(
             metrics_input, metrics_output) == NKB_STATUS_OK);
  assert(metrics_output.has_profit_factor == 1);
  assert(metrics_output.closed_trade_count == 4);
  assert(std::abs(metrics_output.profit_factor - 155.0 / 165.0) < 1e-12);
  assert(std::abs(metrics_output.average_drawdown_percent - 10.0) < 1e-12);
  assert(std::abs(metrics_output.maximum_drawdown_percent - 15.0) < 1e-12);
  assert(std::abs(metrics_output.median_drawdown_percent - 10.0) < 1e-12);

  const NkbEvaluationMetricsInput no_trades_input{
      .trades = nullptr,
      .trade_count = 0,
      .movements = nullptr,
      .movement_count = 0,
      .initial_capital = 1000.0,
  };
  assert(nikaido::evaluation::calculate_performance_metrics(
             no_trades_input, metrics_output) == NKB_STATUS_OK);
  assert(metrics_output.has_profit_factor == 0);
  assert(metrics_output.closed_trade_count == 0);
  assert(metrics_output.average_drawdown_percent == 0.0);
  assert(metrics_output.maximum_drawdown_percent == 0.0);
  assert(metrics_output.median_drawdown_percent == 0.0);

  constexpr auto persisted_results =
      R"({"pair_runs":[{"id":7,"pair_name":"EUR/USD","result":{"initial_capital":1000,"order_history":[{"close_date":"2026-10-12 10:01:00.000000","profit_loss":100,"portfolio_entry_rejected":false,"capital_after_close":1100,"exit_fills":[]},{"close_date":"2026-10-12 10:02:00.000000","profit_loss":-55,"portfolio_entry_rejected":false,"capital_after_close":1045,"exit_fills":[{"date":"2026-10-12 10:02:00.000000","capital_after":1045}]},{"close_date":"2026-10-12 10:03:00.000000","profit_loss":-110,"portfolio_entry_rejected":false,"capital_after_close":935,"exit_fills":[{"date":"2026-10-12 10:03:00.000000","capital_after":935}]},{"close_date":"2026-10-12 10:04:00.000000","profit_loss":55,"portfolio_entry_rejected":false,"capital_after_close":990,"exit_fills":[{"date":"2026-10-12 10:04:00.000000","capital_after":990}]},{"close_date":"2026-10-12 10:05:00.000000","profit_loss":1000,"portfolio_entry_rejected":true,"capital_after_close":100,"exit_fills":[]}]}}]})";
  assert(nikaido::evaluation::calculate_persisted_pair_metrics(
             persisted_results, metrics_output) == NKB_STATUS_OK);
  assert(metrics_output.closed_trade_count == 4);
  assert(std::abs(metrics_output.profit_factor - 155.0 / 165.0) < 1e-12);
  assert(std::abs(metrics_output.average_drawdown_percent - 10.0) < 1e-12);
  assert(std::abs(metrics_output.maximum_drawdown_percent - 15.0) < 1e-12);
  assert(std::abs(metrics_output.median_drawdown_percent - 10.0) < 1e-12);

  NkbMonteCarloResult monte_carlo_results[2]{};
  std::uint64_t trades_per_simulation{};
  NkbMonteCarloSummary monte_carlo_summary{};
  NkbMonteCarloHistogramBin final_equity_histogram[10]{};
  NkbMonteCarloHistogramBin drawdown_histogram[10]{};
  assert(nikaido::evaluation::monte_carlo_from_persisted_result(
             persisted_results, 2, 0, trades_per_simulation,
             NKB_MONTE_CARLO_BOOTSTRAP, NKB_MONTE_CARLO_FIXED_PL, 1000.0,
             15.0, 7, monte_carlo_results, monte_carlo_summary,
             final_equity_histogram, drawdown_histogram) == NKB_STATUS_OK);
  assert(trades_per_simulation == 5);
  assert(monte_carlo_results[0].final_equity >= 0.0);
  assert(monte_carlo_results[1].final_equity >= 0.0);
  assert(monte_carlo_results[0].final_equity <=
         monte_carlo_results[1].final_equity);
  assert(monte_carlo_summary.final_equity_mean >= 0.0);
  assert(monte_carlo_summary.final_equity_p5 <=
         monte_carlo_summary.final_equity_median);
  assert(monte_carlo_summary.probability_of_drawdown >= 0.0);
  std::uint64_t equity_histogram_count{};
  for (const auto &bin : final_equity_histogram) {
    equity_histogram_count += bin.count;
  }
  assert(equity_histogram_count == 2);

  constexpr auto no_closed_trades =
      R"({"pair_runs":[{"result":{"order_history":[]}}]})";
  assert(nikaido::evaluation::monte_carlo_from_persisted_result(
             no_closed_trades, 1, 0, trades_per_simulation,
             NKB_MONTE_CARLO_BOOTSTRAP, NKB_MONTE_CARLO_FIXED_PL, 1000.0,
             20.0, 7, monte_carlo_results, monte_carlo_summary,
             final_equity_histogram, drawdown_histogram) ==
         NKB_STATUS_NO_CLOSED_EVALUATION_TRADES);

  constexpr auto invalid_profit_loss =
      R"({"pair_runs":[{"result":{"order_history":[{"close_date":"2026-10-12","profit_loss":"10"}]}}]})";
  assert(nikaido::evaluation::monte_carlo_from_persisted_result(
             invalid_profit_loss, 1, 0, trades_per_simulation,
             NKB_MONTE_CARLO_BOOTSTRAP, NKB_MONTE_CARLO_FIXED_PL, 1000.0,
             20.0, 7, monte_carlo_results, monte_carlo_summary,
             final_equity_histogram, drawdown_histogram) ==
         NKB_STATUS_INVALID_EVALUATION_TRADE);

  constexpr auto invalid_opening_capital =
      R"({"pair_runs":[{"result":{"order_history":[{"close_date":"2026-10-12","profit_loss":10,"capital_at_open":0}]}}]})";
  assert(nikaido::evaluation::monte_carlo_from_persisted_result(
             invalid_opening_capital, 1, 0, trades_per_simulation,
             NKB_MONTE_CARLO_BOOTSTRAP, NKB_MONTE_CARLO_COMPOUNDED_RETURN,
             1000.0, 20.0, 7, monte_carlo_results, monte_carlo_summary,
             final_equity_histogram, drawdown_histogram) ==
         NKB_STATUS_INVALID_EVALUATION_TRADE);

  assert(nikaido::evaluation::monte_carlo_from_persisted_result(
             persisted_results, 2, 4, trades_per_simulation,
             NKB_MONTE_CARLO_SHUFFLE, NKB_MONTE_CARLO_FIXED_PL, 1000.0,
             20.0, 7, monte_carlo_results, monte_carlo_summary,
             final_equity_histogram, drawdown_histogram) ==
         NKB_STATUS_INVALID_ARGUMENT);

  std::vector<NkbMonteCarloResult> large_simulation_results(10001);
  assert(nikaido::evaluation::monte_carlo_from_persisted_result(
             persisted_results, large_simulation_results.size(), 1,
             trades_per_simulation,
             NKB_MONTE_CARLO_BOOTSTRAP, NKB_MONTE_CARLO_FIXED_PL, 1000.0,
             20.0, 7, large_simulation_results.data(), monte_carlo_summary,
             final_equity_histogram, drawdown_histogram) ==
         NKB_STATUS_OK);

  constexpr auto stress_result =
      R"({"pair_runs":[{"result":{"pair":"EUR/USD","initial_capital":1000,"execution_config":{"slippage_enabled":false},"order_history":[{"signal":"long","entry_price":100,"stop_loss":90,"position_size":1,"pnl_multiplier":1,"close_date":"2026-10-12","close_reason":"take_profit","close_price":110,"profit_loss":10,"adverse_extreme":{"price":105},"portfolio_entry_rejected":false}]}}]})";
  NkbPersistedStressMetricsOutput stress_output{};
  assert(nikaido::evaluation::calculate_persisted_fluctuation_stress_metrics(
             stress_result, 1.0, stress_output) == NKB_STATUS_OK);
  assert(stress_output.baseline.has_profit_factor == 0);
  assert(stress_output.baseline.values[0] == 10.0);
  assert(stress_output.scenario.values[0] == 5.0);
  assert(stress_output.scenario.values[7] == 1.0);
  assert(stress_output.scenario.values[17] == 100.0);

  constexpr auto spread_result =
      R"({"pair_runs":[{"pair_name":"EUR/USD","result":{"results":[{"pair":"EUR/USD","candle":{"price_date":"2026-10-12 09:00:00","intrabar_phase":"open","bid_open":1.1,"ask_open":1.1002}},{"pair":"EUR/USD","candle":{"price_date":"2026-10-12 10:00:00","intrabar_phase":"close","bid_open":1.11,"ask_open":1.1104}}],"order_history":[{"id":7,"pair":"EUR/USD","signal":"long","open_date":"2026-10-12 09:00:00","close_date":"2026-10-12 10:00:00","entry_price":1.1002,"entry_price_source":"ask_open","close_price":1.11,"close_reason":"take_profit","stop_loss":1.09,"position_size":1,"closed_position_size":1,"remaining_position_size":0,"pnl_multiplier":1,"profit_loss":10,"realized_profit_loss":10,"entry_fills":[{"quantity":1,"date":"2026-10-12 09:00:00","source":"ask_open"}],"exit_fills":[{"quantity":1,"date":"2026-10-12 10:00:00","source":"close"}]}]}}]})";
  std::string spread_json;
  assert(nikaido::evaluation::calculate_persisted_spread_stress(
             spread_result, 1.0, false, spread_json) == NKB_STATUS_OK);
  iguana::jvalue spread_output;
  iguana::parse(spread_output, spread_json);
  const auto spread_number = [](const iguana::jvalue &value,
                                const std::string &key) {
    const auto &fields = std::get<iguana::jobject>(value);
    const auto &field = fields.at(key);
    return field.is_int() ? static_cast<double>(field.get<int>())
                          : field.get<double>();
  };
  assert(spread_number(spread_output, "trades_with_observed_spread") == 1.0);
  assert(std::abs(spread_number(spread_output, "additional_entry_cost") - 0.00005) <
         1e-12);
  assert(std::abs(spread_number(spread_output, "additional_exit_cost") - 0.00005) <
         1e-12);
  assert(std::abs(spread_number(spread_output, "scenario_net_profit_loss") - 9.9999) <
         1e-12);

  constexpr auto spread_stop_result =
      R"({"pair_runs":[{"pair_name":"EUR/USD","result":{"results":[{"pair":"EUR/USD","candle":{"price_date":"2026-10-12 09:00:00","intrabar_phase":"open","bid_open":1.1,"ask_open":1.1002}},{"pair":"EUR/USD","candle":{"price_date":"2026-10-12 10:00:00","intrabar_phase":"close","bid_open":1.11,"ask_open":1.1104}}],"order_history":[{"id":7,"pair":"EUR/USD","signal":"long","open_date":"2026-10-12 09:00:00","close_date":"2026-10-12 10:00:00","entry_price":1.1002,"entry_price_source":"ask_open","close_price":1.11,"close_reason":"take_profit","stop_loss":1.1,"position_size":1,"closed_position_size":1,"remaining_position_size":0,"pnl_multiplier":1,"profit_loss":10,"realized_profit_loss":10,"adverse_extreme":{"price":1.10005},"entry_fills":[{"quantity":1,"date":"2026-10-12 09:00:00","source":"ask_open"}],"exit_fills":[{"quantity":1,"date":"2026-10-12 10:00:00","source":"close"}]}]}}]})";
  assert(nikaido::evaluation::calculate_persisted_spread_stress(
             spread_stop_result, 1.0, false, spread_json) == NKB_STATUS_OK);
  iguana::parse(spread_output, spread_json);
  assert(spread_number(spread_output, "stop_loss_touched_count") == 1.0);
  assert(spread_number(spread_output,
                       "stop_loss_triggered_by_spread_count") == 1.0);
  assert(std::abs(spread_number(spread_output, "scenario_net_profit_loss") -
                  9.9899) < 1e-12);

  constexpr auto overall_spread_result =
      R"({"result":{"results":[{"pair":"EUR/USD","candle":{"price_date":"2026-10-12 09:00:00","intrabar_phase":"open","bid_open":1.1,"ask_open":1.1002}}],"order_history":[{"id":7,"pair":"EUR/USD","signal":"long","open_date":"2026-10-12 09:00:00","close_date":null,"entry_price":1.1002,"entry_price_source":"ask_open","stop_loss":1.09,"position_size":1,"closed_position_size":0,"remaining_position_size":1,"pnl_multiplier":1,"profit_loss":null,"realized_profit_loss":null,"entry_fills":[{"quantity":1,"date":"2026-10-12 09:00:00","source":"ask_open"}],"exit_fills":[]}]}})";
  assert(nikaido::evaluation::calculate_persisted_spread_stress(
             overall_spread_result, 1.0, false, spread_json) == NKB_STATUS_OK);
  iguana::parse(spread_output, spread_json);
  assert(spread_number(spread_output, "trades_with_observed_spread") == 1.0);
  assert(std::abs(spread_number(spread_output, "scenario_net_profit_loss") + 0.00005) <
         1e-12);

  constexpr auto unobserved_spread_result =
      R"({"pair_runs":[{"pair_name":"EUR/USD","result":{"results":[{"pair":"EUR/USD","candle":{"price_date":"2026-10-12 09:00:00","intrabar_phase":"open"}}],"order_history":[{"id":7,"pair":"EUR/USD","signal":"long","open_date":"2026-10-12 09:00:00","close_date":null,"entry_price":1.1,"position_size":1,"remaining_position_size":1,"pnl_multiplier":1,"entry_fills":[]}]}}]})";
  assert(nikaido::evaluation::calculate_persisted_spread_stress(
             unobserved_spread_result, 1.0, false, spread_json) ==
         NKB_STATUS_NO_OBSERVED_SPREAD);
  assert(nikaido::evaluation::calculate_persisted_spread_stress(
             unobserved_spread_result, 1.0, true, spread_json) ==
         NKB_STATUS_OK);
  iguana::parse(spread_output, spread_json);
  assert(spread_number(spread_output, "trades_with_observed_spread") == 0.0);

  assert(nikaido::evaluation::calculate_persisted_fluctuation_stress_metrics(
             stress_result, 0.0, stress_output) == NKB_STATUS_OK);
  assert(stress_output.baseline.values[0] ==
         stress_output.scenario.values[0]);
  assert(stress_output.baseline.values[5] ==
         stress_output.scenario.values[5]);

  constexpr auto mixed_stress_result =
      R"({"pair_runs":[{"result":{"pair":"EUR/USD","initial_capital":1000,"execution_config":{"slippage_enabled":false},"order_history":[{"signal":"long","entry_price":100,"stop_loss":90,"position_size":1,"pnl_multiplier":1,"close_date":"2026-10-12","close_reason":"take_profit","close_price":110,"profit_loss":10,"adverse_extreme":{"price":105},"portfolio_entry_rejected":false},{"signal":"long","entry_price":100,"stop_loss":90,"position_size":1,"pnl_multiplier":1,"close_date":"2026-10-13","close_reason":"other","close_price":95,"profit_loss":-5,"favorable_extreme":{"price":105},"portfolio_entry_rejected":false},{"portfolio_entry_rejected":true,"profit_loss":500}]}}]})";
  assert(nikaido::evaluation::calculate_persisted_fluctuation_stress_metrics(
             mixed_stress_result, 0.5, stress_output) == NKB_STATUS_OK);
  assert(stress_output.baseline.values[0] == 5.0);
  assert(stress_output.baseline.values[2] == 2.0);
  assert(stress_output.baseline.values[4] == 2.0);
  assert(stress_output.baseline.values[3] == 5.0);
  assert(stress_output.scenario.values[0] == 0.0);
  assert(stress_output.scenario.values[2] == 1.0);
  assert(stress_output.scenario.values[3] == 7.5);
  assert(stress_output.scenario.values[7] == 2.0);
  assert(stress_output.scenario.values[12] == 1.0);
  assert(stress_output.scenario.values[13] == 1.0);
  assert(stress_output.scenario.values[17] == 100.0);

  constexpr auto jpy_stress_result =
      R"({"pair_runs":[{"result":{"pair":"EUR/jpy","initial_capital":1000,"execution_config":{"slippage_enabled":true,"slippage_pips":1},"order_history":[{"signal":"long","entry_price":100,"stop_loss":90,"position_size":1,"pnl_multiplier":1,"close_date":"2026-10-12","close_reason":"take_profit","close_price":110,"profit_loss":10,"adverse_extreme":{"price":105},"portfolio_entry_rejected":false}]}}]})";
  assert(nikaido::evaluation::calculate_persisted_fluctuation_stress_metrics(
             jpy_stress_result, 5.0, stress_output) == NKB_STATUS_OK);
  assert(std::abs(stress_output.scenario.values[0] - -10.01) < 1e-10);
  assert(stress_output.scenario.values[5] == 1.0);
  assert(stress_output.scenario.values[7] == 0.0);
  iguana::jvalue stress_evaluation;
  iguana::parse(stress_evaluation, std::string_view(jpy_stress_result));
  NkbPersistedStressMetricsOutput direct_stress_output{};
  assert(nikaido::evaluation::
             calculate_persisted_fluctuation_stress_metrics_from_value(
                 stress_evaluation, 5.0, direct_stress_output) ==
         NKB_STATUS_OK);
  assert(direct_stress_output.scenario.values[0] ==
         stress_output.scenario.values[0]);

  return 0;
}
