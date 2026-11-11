#include "modules/evaluation/Process/OverallEvaluation.hpp"
#include "modules/evaluation/Process/MonteCarlo.hpp"

#include <iguana/json_reader.hpp>

#include <cassert>
#include <cmath>
#include <string>

namespace {

const iguana::jvalue *member(const iguana::jvalue &value,
                             const std::string &key) {
  if (!value.is_object()) {
    return nullptr;
  }
  const auto &object = std::get<iguana::jobject>(value);
  const auto found = object.find(key);
  return found == object.end() ? nullptr : &found->second;
}

double number(const iguana::jvalue &value, const std::string &key) {
  const auto *field = member(value, key);
  assert(field != nullptr && field->is_number());
  return field->is_int() ? static_cast<double>(field->get<int>())
                         : field->get<double>();
}

iguana::jvalue combine(const std::string &results,
                       const std::string &configuration) {
  const auto response =
      nikaido::evaluation::combine_persisted_overall_evaluation(
          results, configuration, "Forex");
  iguana::jvalue parsed;
  iguana::parse(parsed, response);
  return parsed;
}

void shared_capital_scales_order_fills_costs_and_final_capital() {
  const auto results = R"json({
    "pair_runs": [
      {"id":1,"pair_name":"EUR/USD","result":{"initial_capital":100,"ending_capital":150,
        "results":[],"order_history":[{"id":1,"open_date":"2026-10-10 10:00:00",
          "close_date":"2026-10-10 11:00:00","signal":"long","entry_price":100,
          "stop_loss":90,"take_profit":120,"strategy_quantity":8,"quantity_unit":"units",
          "quantity_multiplier":1,"pnl_multiplier":1,"requested_position_size":8,
          "requested_initial_margin":0,"position_size":8,"remaining_entry_quantity":0,
          "remaining_position_size":0,"closed_position_size":8,"risk_amount":80,
          "requested_risk_amount":80,"cancelled_entry_quantity":0,
          "gross_realized_profit_loss":50,"trade_costs":{"commission":4},
          "realized_profit_loss":46,"profit_loss":46,"capital_at_open":100,
          "entry_fills":[{"quantity":8,"date":"2026-10-10 10:00:00",
            "trade_costs":{"commission":2}}],
          "exit_fills":[{"quantity":8,"date":"2026-10-10 11:00:00",
            "profit_loss":48,"gross_profit_loss":50,
            "trade_costs":{"commission":2}}]}]}},
      {"id":2,"pair_name":"EUR/USD","result":{"initial_capital":100,"ending_capital":150,
        "results":[],"order_history":[{"id":1,"open_date":"2026-10-10 10:00:00",
          "close_date":"2026-10-10 11:00:00","signal":"long","entry_price":100,
          "stop_loss":90,"take_profit":120,"strategy_quantity":8,"quantity_unit":"units",
          "quantity_multiplier":1,"pnl_multiplier":1,"requested_position_size":8,
          "requested_initial_margin":0,"position_size":8,"remaining_entry_quantity":0,
          "remaining_position_size":0,"closed_position_size":8,"risk_amount":80,
          "requested_risk_amount":80,"cancelled_entry_quantity":0,
          "gross_realized_profit_loss":50,"trade_costs":{"commission":4},
          "realized_profit_loss":46,"profit_loss":46,"capital_at_open":100,
          "entry_fills":[{"quantity":8,"date":"2026-10-10 10:00:00",
            "trade_costs":{"commission":2}}],
          "exit_fills":[{"quantity":8,"date":"2026-10-10 11:00:00",
            "profit_loss":48,"gross_profit_loss":50,
            "trade_costs":{"commission":2}}]}]}}
    ]
  })json";
  const auto config = R"json({
    "initial_capital":"100","capital_mode":"shared","timeframe_name":"1h",
    "from":"2026-10-10 00:00:00","to":"2026-10-12 23:59:59",
    "slippage_pips":"2.5","maximum_slippage":"4","minimum_slippage":"0",
    "trade_costs":{"enabled":"true","commission":{"enabled":"true",
      "method":"per_order","rate":2}}
  })json";

  const auto response = combine(results, config);
  const auto *overall = member(response, "result");
  assert(overall != nullptr);
  assert(number(*overall, "initial_capital") == 100.0);
  assert(number(*overall, "ending_capital") == 152.0);
  const auto *history = member(*overall, "order_history");
  assert(history != nullptr && history->is_array());
  const auto &orders = history->get<iguana::jarray>();
  assert(orders.size() == 2);
  for (const auto &order : orders) {
    assert(std::abs(number(order, "portfolio_allocation_factor") - 0.6) <
           1e-12);
    assert(std::abs(number(order, "profit_loss") - 26.0) < 1e-12);
    const auto *fills = member(order, "exit_fills");
    assert(fills != nullptr && fills->is_array());
    assert(
        std::abs(number(fills->get<iguana::jarray>().front(), "profit_loss") -
                 28.0) < 1e-12);
  }
  const auto *metrics = member(response, "performance_metrics");
  assert(metrics != nullptr);
  assert(number(*metrics, "closedTradeCount") == 2.0);
  const auto *execution = member(*overall, "execution_config");
  assert(execution != nullptr);
  assert(number(*execution, "slippage_pips") == 2.5);
  assert(number(*execution, "maximum_slippage") == 4.0);

  NkbMonteCarloResult simulations[1]{};
  std::uint64_t trades_per_simulation{};
  NkbMonteCarloSummary summary{};
  NkbMonteCarloHistogramBin final_equity_histogram[10]{};
  NkbMonteCarloHistogramBin drawdown_histogram[10]{};
  assert(nikaido::evaluation::monte_carlo_from_persisted_overall_result(
             results, config, "Forex", 1, 0, trades_per_simulation,
             NKB_MONTE_CARLO_SHUFFLE, NKB_MONTE_CARLO_FIXED_PL, 100.0,
             20.0, 7, simulations, summary, final_equity_histogram,
             drawdown_histogram) == NKB_STATUS_OK);
  assert(trades_per_simulation == 2);
  assert(simulations[0].final_equity == 152.0);
  assert(summary.final_equity_median == 152.0);
  std::uint64_t sampled_count{};
  for (const auto &bin : final_equity_histogram) {
    sampled_count += bin.count;
  }
  assert(sampled_count == 1);
}

void separate_capital_preserves_pair_accounts_and_ordering() {
  const auto results = R"json({
    "pair_runs": [
      {"id":3,"pair_name":"GBP/USD","result":{"initial_capital":80,"ending_capital":70,
        "results":[{"candle":{"price_date":"2026-10-10 10:02:00"}}],
        "order_history":[{"id":1,"open_date":"2026-10-10 10:00:00",
          "close_date":"2026-10-10 10:03:00","signal":"long","entry_price":100,
          "stop_loss":90,"take_profit":120,"strategy_quantity":1,"quantity_unit":"units",
          "quantity_multiplier":1,"pnl_multiplier":1,"requested_position_size":1,
          "requested_risk_amount":10,"requested_initial_margin":0,
          "capital_at_open":80,"profit_loss":-10,"entry_fills":[],"exit_fills":[]}]}},
      {"id":4,"pair_name":"EUR/USD","result":{"initial_capital":20,"ending_capital":25,
        "results":[{"candle":{"price_date":"2026-10-10 10:01:00"}}],
        "order_history":[{"id":2,"open_date":"2026-10-10 09:00:00",
          "close_date":"2026-10-10 10:00:00","signal":"long","entry_price":100,
          "stop_loss":90,"take_profit":120,"strategy_quantity":1,"quantity_unit":"units",
          "quantity_multiplier":1,"pnl_multiplier":1,"requested_position_size":1,
          "requested_risk_amount":10,"requested_initial_margin":0,
          "capital_at_open":20,"profit_loss":5,"entry_fills":[],"exit_fills":[]}]}}
    ]
  })json";
  const auto config = R"json({
    "initial_capital":100,"capital_mode":"separate","timeframe_name":"1h",
    "from":"2026-10-10 00:00:00","to":"2026-10-12 23:59:59"
  })json";

  const auto response = combine(results, config);
  const auto *overall = member(response, "result");
  assert(overall != nullptr);
  assert(number(*overall, "initial_capital") == 100.0);
  assert(number(*overall, "ending_capital") == 95.0);
  const auto *decisions = member(*overall, "results");
  assert(decisions != nullptr && decisions->is_array());
  const auto &ordered = decisions->get<iguana::jarray>();
  assert(ordered.size() == 2);
  assert(member(ordered.front(), "pair")->get<std::string>() == "EUR/USD");
  const auto *metrics = member(response, "performance_metrics");
  assert(metrics != nullptr);
  assert(number(*metrics, "closedTradeCount") == 2.0);
  assert(std::abs(number(*metrics, "maximumDrawdownPercent") -
                  (10.0 / 105.0 * 100.0)) < 1e-10);
}

void shared_capital_applies_cash_flows_and_drops_flows_for_rejected_entries() {
  const auto base_result = R"json({
    "pair_runs":[{
      "id":5,
      "pair_name":"EUR/USD",
      "result":{
        "initial_capital":100,"ending_capital":110,"results":[],
        "order_history":[{
          "id":7,"open_date":"2026-10-10 10:00:00",
          "close_date":"2026-10-10 11:00:00","signal":"long",
          "entry_price":100,"stop_loss":90,"take_profit":120,
          "strategy_quantity":1,"quantity_unit":"units","quantity_multiplier":1,
          "pnl_multiplier":1,"requested_position_size":1,
          "requested_initial_margin":0,"position_size":1,
          "remaining_entry_quantity":0,"remaining_position_size":0,
          "closed_position_size":1,"risk_amount":10,
          "requested_risk_amount":10,"cancelled_entry_quantity":0,
          "gross_realized_profit_loss":10,"trade_costs":{},
          "realized_profit_loss":10,"profit_loss":10,"capital_at_open":100,
          "entry_fills":[],"exit_fills":[]
        }],
        "cash_flows":[{"order_id":7,"recognized_at":"2026-10-10 10:30:00",
          "amount":20}]
      }
    }]
  })json";
  const auto base_config = R"json({
    "initial_capital":100,"capital_mode":"shared","timeframe_name":"1h",
    "from":"2026-10-10 00:00:00","to":"2026-10-12 23:59:59"
  })json";
  auto response = combine(base_result, base_config);
  const auto *overall = member(response, "result");
  assert(overall != nullptr);
  assert(number(*overall, "ending_capital") == 130.0);
  assert(number(*overall, "cash_flow_total") == 20.0);
  assert(member(*overall, "cash_flows")->get<iguana::jarray>().size() == 1);

  const auto rejected_result = R"json({
    "pair_runs":[{
      "id":6,
      "pair_name":"EUR/USD",
      "result":{
        "initial_capital":10,"ending_capital":10,"results":[],
        "order_history":[{
          "id":8,"open_date":"2026-10-10 10:00:00",
          "close_date":"2026-10-10 11:00:00","signal":"long",
          "entry_price":100,"stop_loss":90,"take_profit":120,
          "strategy_quantity":1,"quantity_unit":"units","quantity_multiplier":1,
          "pnl_multiplier":1,"requested_position_size":1,
          "requested_initial_margin":0,"position_size":1,
          "remaining_entry_quantity":0,"remaining_position_size":0,
          "closed_position_size":1,"risk_amount":10,
          "requested_risk_amount":10,"cancelled_entry_quantity":0,
          "gross_realized_profit_loss":10,"trade_costs":{"commission":10},
          "realized_profit_loss":0,"profit_loss":0,"capital_at_open":10,
          "entry_fills":[{"quantity":1,"date":"2026-10-10 10:00:00",
            "trade_costs":{"commission":10}}],
          "exit_fills":[]
        }],
        "cash_flows":[{"order_id":8,"recognized_at":"2026-10-10 10:30:00",
          "amount":20}]
      }
    }]
  })json";
  const auto rejected_config = R"json({
    "initial_capital":10,"capital_mode":"shared","timeframe_name":"1h",
    "from":"2026-10-10 00:00:00","to":"2026-10-12 23:59:59",
    "trade_costs":{"enabled":true,"commission":{"enabled":true,
      "method":"per_order","rate":10}}
  })json";
  response = combine(rejected_result, rejected_config);
  overall = member(response, "result");
  assert(overall != nullptr);
  assert(number(*overall, "ending_capital") == 10.0);
  assert(number(*overall, "cash_flow_total") == 0.0);
  assert(member(*overall, "cash_flows")->get<iguana::jarray>().empty());
  const auto &orders = member(*overall, "order_history")->get<iguana::jarray>();
  assert(orders.size() == 1);
  assert(member(orders.front(), "portfolio_entry_rejected")->get<bool>());
}

void unsupported_overall_modes_remain_validation_errors() {
  bool rejected_portfolio_target = false;
  try {
    (void)combine(R"json({"pair_runs":[]})json",
                  R"json({"decision_mode":"portfolio_target"})json");
  } catch (const std::invalid_argument &exception) {
    rejected_portfolio_target = std::string(exception.what()) ==
                                "Portfolio target mode is no longer supported.";
  }
  assert(rejected_portfolio_target);

  bool rejected_capital_mode = false;
  try {
    (void)combine(
        R"json({"pair_runs":[{"pair_name":"EUR/USD","result":{"results":[],"order_history":[]}}]})json",
        R"json({"capital_mode":"unknown","initial_capital":100})json");
  } catch (const std::invalid_argument &exception) {
    rejected_capital_mode =
        std::string(exception.what()) ==
        "The market-type run has an unsupported capital mode.";
  }
  assert(rejected_capital_mode);
}

void stress_aggregation_skips_decisions_and_performance_metrics() {
  const auto evaluation =
      nikaido::evaluation::combine_persisted_overall_evaluation_value(
          R"json({"pair_runs":[{"id":1,"pair_name":"EUR/USD","result":{
            "initial_capital":100,"ending_capital":100,
            "results":[{"candle":{"price_date":"2026-10-10 10:00:00"}}],
            "order_history":[]}}]})json",
          R"json({"initial_capital":100,"capital_mode":"separate",
            "timeframe_name":"1h","from":"2026-10-10 00:00:00",
            "to":"2026-10-12 23:59:59"})json",
          "Forex", false, false);
  const auto *result = member(evaluation, "result");
  assert(result != nullptr);
  const auto *decisions = member(*result, "results");
  assert(decisions != nullptr && decisions->is_array());
  assert(decisions->get<iguana::jarray>().empty());
  const auto *metrics = member(evaluation, "performance_metrics");
  assert(metrics != nullptr && metrics->is_object());
  assert(std::get<iguana::jobject>(*metrics).empty());
}

} // namespace

int main() {
  shared_capital_scales_order_fills_costs_and_final_capital();
  separate_capital_preserves_pair_accounts_and_ordering();
  shared_capital_applies_cash_flows_and_drops_flows_for_rejected_entries();
  unsupported_overall_modes_remain_validation_errors();
  stress_aggregation_skips_decisions_and_performance_metrics();
}
