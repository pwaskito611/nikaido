#include "MonteCarlo.hpp"

#include "nikaido_native.h"
#include "modules/evaluation/Process/OverallEvaluation.hpp"

#include <iguana/json_reader.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace nikaido::evaluation {
namespace {

constexpr std::uint64_t max_items = 100'000'000;
constexpr std::uint64_t max_persisted_simulated_trades = 10'000'000;

bool finite(double value) noexcept { return std::isfinite(value); }

std::uint64_t bounded_random(std::mt19937 &engine,
                             std::uint64_t bound) noexcept {
  const auto threshold = static_cast<std::uint64_t>(-bound) % bound;
  for (;;) {
    const auto value = (static_cast<std::uint64_t>(engine()) << 32) | engine();
    if (value >= threshold) {
      return value % bound;
    }
  }
}

const iguana::jvalue *member(const iguana::jvalue &value,
                             std::string_view key) {
  if (!value.is_object()) {
    return nullptr;
  }
  const auto &object = std::get<iguana::jobject>(value);
  const auto found = object.find(std::string(key));
  return found == object.end() ? nullptr : &found->second;
}

bool numeric_value(const iguana::jvalue *value, double &result) {
  if (value == nullptr || !value->is_number()) {
    return false;
  }
  result = value->is_int() ? static_cast<double>(value->get<int>())
                           : value->get<double>();
  return finite(result);
}

double quantile(const std::vector<double> &sorted_values,
                double probability) noexcept {
  const auto position =
      probability * static_cast<double>(sorted_values.size() - 1);
  const auto lower_index = static_cast<std::size_t>(position);
  if (lower_index + 1 == sorted_values.size()) {
    return sorted_values[lower_index];
  }
  const auto fraction = position - static_cast<double>(lower_index);
  return sorted_values[lower_index] +
         (sorted_values[lower_index + 1] - sorted_values[lower_index]) *
             fraction;
}

void build_histogram(const std::vector<double> &sorted_values,
                     NkbMonteCarloHistogramBin *bins) noexcept {
  const auto minimum = sorted_values.front();
  const auto maximum = sorted_values.back();
  const auto range = maximum - minimum;
  for (std::size_t index = 0; index < 10; ++index) {
    bins[index] = {
        minimum + range * static_cast<double>(index) / 10.0,
        minimum + range * static_cast<double>(index + 1) / 10.0,
        0};
  }
  for (const auto value : sorted_values) {
    const auto index =
        range == 0.0
            ? std::size_t{0}
            : std::min(static_cast<std::size_t>(
                           std::floor((value - minimum) / range * 10.0)),
                       std::size_t{9});
    ++bins[index].count;
  }
}

std::int32_t monte_carlo_from_orders(
    const iguana::jarray &orders, std::uint64_t simulation_count,
    std::uint64_t requested_trades_per_simulation,
    std::uint64_t &actual_trades_per_simulation, std::int32_t method,
    std::int32_t risk_model, double initial_capital,
    double drawdown_threshold_percent, std::uint32_t random_seed,
    NkbMonteCarloResult *output, NkbMonteCarloSummary &summary,
    NkbMonteCarloHistogramBin *final_equity_histogram,
    NkbMonteCarloHistogramBin *maximum_drawdown_percent_histogram) {
  if (orders.size() > max_items) {
    return NKB_STATUS_OVERFLOW;
  }

  std::vector<double> profit_loss;
  std::vector<double> capital_at_open;
  profit_loss.reserve(orders.size());
  capital_at_open.reserve(orders.size());
  for (const auto &order : orders) {
    const auto *closed = member(order, "close_date");
    if (closed == nullptr || closed->is_null()) {
      continue;
    }
    double trade_profit_loss{};
    if (!numeric_value(member(order, "profit_loss"), trade_profit_loss)) {
      return NKB_STATUS_INVALID_EVALUATION_TRADE;
    }
    profit_loss.push_back(trade_profit_loss);
    if (risk_model == NKB_MONTE_CARLO_COMPOUNDED_RETURN) {
      double opening_capital{};
      if (!numeric_value(member(order, "capital_at_open"), opening_capital) ||
          opening_capital <= 0.0) {
        return NKB_STATUS_INVALID_EVALUATION_TRADE;
      }
      capital_at_open.push_back(opening_capital);
    }
  }
  if (profit_loss.empty()) {
    return NKB_STATUS_NO_CLOSED_EVALUATION_TRADES;
  }
  actual_trades_per_simulation =
      requested_trades_per_simulation == 0
          ? static_cast<std::uint64_t>(profit_loss.size())
          : requested_trades_per_simulation;
  if (simulation_count >
      max_persisted_simulated_trades / actual_trades_per_simulation) {
    return NKB_STATUS_EVALUATION_WORKLOAD_LIMIT_EXCEEDED;
  }
  if (method == NKB_MONTE_CARLO_SHUFFLE &&
      actual_trades_per_simulation != profit_loss.size()) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  const auto status = monte_carlo(
      profit_loss.data(),
      risk_model == NKB_MONTE_CARLO_COMPOUNDED_RETURN
          ? capital_at_open.data()
          : nullptr,
      static_cast<std::uint64_t>(profit_loss.size()), simulation_count,
      actual_trades_per_simulation, method, risk_model, initial_capital,
      random_seed, output);
  if (status != NKB_STATUS_OK) {
    return status;
  }

  std::vector<double> final_equities;
  std::vector<double> drawdowns_percent;
  std::vector<double> drawdowns_amount;
  final_equities.reserve(static_cast<std::size_t>(simulation_count));
  drawdowns_percent.reserve(static_cast<std::size_t>(simulation_count));
  drawdowns_amount.reserve(static_cast<std::size_t>(simulation_count));
  for (std::uint64_t index = 0; index < simulation_count; ++index) {
    const auto &result = output[index];
    final_equities.push_back(result.final_equity);
    drawdowns_percent.push_back(result.maximum_drawdown_percent);
    drawdowns_amount.push_back(result.maximum_drawdown_amount);
  }
  std::sort(final_equities.begin(), final_equities.end());
  std::sort(drawdowns_percent.begin(), drawdowns_percent.end());
  std::sort(drawdowns_amount.begin(), drawdowns_amount.end());
  for (std::uint64_t index = 0; index < simulation_count; ++index) {
    output[index].final_equity =
        final_equities[static_cast<std::size_t>(index)];
    output[index].maximum_drawdown_percent =
        drawdowns_percent[static_cast<std::size_t>(index)];
    output[index].maximum_drawdown_amount =
        drawdowns_amount[static_cast<std::size_t>(index)];
  }

  const auto count = static_cast<double>(simulation_count);
  const auto equity_sum =
      std::accumulate(final_equities.begin(), final_equities.end(), 0.0L);
  const auto loss_count = std::count_if(
      final_equities.begin(), final_equities.end(),
      [initial_capital](double equity) { return equity < initial_capital; });
  const auto drawdown_count = std::count_if(
      drawdowns_percent.begin(), drawdowns_percent.end(),
      [drawdown_threshold_percent](double drawdown) {
        return drawdown >= drawdown_threshold_percent;
      });
  summary = {
      quantile(final_equities, 0.5),
      static_cast<double>(equity_sum / count),
      quantile(final_equities, 0.05),
      quantile(final_equities, 0.25),
      quantile(final_equities, 0.75),
      quantile(final_equities, 0.95),
      quantile(drawdowns_percent, 0.5),
      quantile(drawdowns_percent, 0.95),
      drawdowns_percent.back(),
      quantile(drawdowns_amount, 0.5),
      quantile(drawdowns_amount, 0.95),
      drawdowns_amount.back(),
      static_cast<double>(loss_count) / count * 100.0,
      static_cast<double>(drawdown_count) / count * 100.0};
  build_histogram(final_equities, final_equity_histogram);
  build_histogram(drawdowns_percent, maximum_drawdown_percent_histogram);
  return NKB_STATUS_OK;
}

} // namespace

std::int32_t
monte_carlo(const double *profit_loss, const double *capital_at_open,
            std::uint64_t trade_count, std::uint64_t simulation_count,
            std::uint64_t trades_per_simulation, std::int32_t method,
            std::int32_t risk_model, double initial_capital,
            std::uint32_t random_seed, NkbMonteCarloResult *output) {
  if (profit_loss == nullptr || output == nullptr || trade_count == 0 ||
      trade_count > max_items || simulation_count == 0 ||
      simulation_count > max_items || trades_per_simulation == 0 ||
      trades_per_simulation > max_items ||
      simulation_count > max_items / trades_per_simulation ||
      !finite(initial_capital) || initial_capital <= 0.0 ||
      (method != NKB_MONTE_CARLO_SHUFFLE &&
       method != NKB_MONTE_CARLO_BOOTSTRAP) ||
      (risk_model != NKB_MONTE_CARLO_FIXED_PL &&
       risk_model != NKB_MONTE_CARLO_COMPOUNDED_RETURN) ||
      (method == NKB_MONTE_CARLO_SHUFFLE &&
       trades_per_simulation != trade_count) ||
      (risk_model == NKB_MONTE_CARLO_COMPOUNDED_RETURN &&
       capital_at_open == nullptr)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  for (std::uint64_t index = 0; index < trade_count; ++index) {
    if (!finite(profit_loss[index]) ||
        (risk_model == NKB_MONTE_CARLO_COMPOUNDED_RETURN &&
         (!finite(capital_at_open[index]) || capital_at_open[index] <= 0.0))) {
      return NKB_STATUS_INVALID_VALUE;
    }
  }

  std::mt19937 engine(random_seed);
  std::vector<std::uint64_t> indices(static_cast<std::size_t>(trade_count));
  std::iota(indices.begin(), indices.end(), std::uint64_t{0});
  for (std::uint64_t simulation = 0; simulation < simulation_count;
       ++simulation) {
    if (method == NKB_MONTE_CARLO_SHUFFLE) {
      for (std::uint64_t index = trade_count; index > 1; --index) {
        const auto swap_index = bounded_random(engine, index);
        std::swap(indices[static_cast<std::size_t>(index - 1)],
                  indices[static_cast<std::size_t>(swap_index)]);
      }
    }
    auto equity = initial_capital;
    auto peak_equity = initial_capital;
    auto maximum_drawdown_amount = 0.0;
    auto maximum_drawdown_percent = 0.0;
    for (std::uint64_t step = 0; step < trades_per_simulation; ++step) {
      const auto trade_index = method == NKB_MONTE_CARLO_SHUFFLE
                                   ? indices[static_cast<std::size_t>(step)]
                                   : bounded_random(engine, trade_count);
      const auto next_equity =
          risk_model == NKB_MONTE_CARLO_FIXED_PL
              ? equity + profit_loss[trade_index]
              : equity * (1.0 + profit_loss[trade_index] /
                                    capital_at_open[trade_index]);
      if (!finite(next_equity)) {
        return NKB_STATUS_OVERFLOW;
      }
      if (next_equity <= 0.0) {
        equity = 0.0;
        maximum_drawdown_amount =
            std::max(maximum_drawdown_amount, peak_equity);
        maximum_drawdown_percent = 100.0;
        break;
      }
      equity = next_equity;
      peak_equity = std::max(peak_equity, equity);
      const auto drawdown_amount = peak_equity - equity;
      const auto drawdown_percent =
          peak_equity > 0.0 ? drawdown_amount / peak_equity * 100.0 : 100.0;
      maximum_drawdown_amount =
          std::max(maximum_drawdown_amount, drawdown_amount);
      maximum_drawdown_percent =
          std::max(maximum_drawdown_percent, drawdown_percent);
    }
    output[simulation] = {equity, maximum_drawdown_percent,
                          maximum_drawdown_amount};
  }
  return NKB_STATUS_OK;
}

std::int32_t monte_carlo_from_persisted_result(
    std::string_view result_json, std::uint64_t simulation_count,
    std::uint64_t requested_trades_per_simulation,
    std::uint64_t &actual_trades_per_simulation, std::int32_t method,
    std::int32_t risk_model, double initial_capital,
    double drawdown_threshold_percent, std::uint32_t random_seed,
    NkbMonteCarloResult *output, NkbMonteCarloSummary &summary,
    NkbMonteCarloHistogramBin *final_equity_histogram,
    NkbMonteCarloHistogramBin *maximum_drawdown_percent_histogram) {
  if (result_json.empty() || output == nullptr ||
      final_equity_histogram == nullptr ||
      maximum_drawdown_percent_histogram == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  if (simulation_count == 0 || simulation_count > 10'000 ||
      requested_trades_per_simulation > 10'000 ||
      !finite(drawdown_threshold_percent) || drawdown_threshold_percent < 0.0 ||
      drawdown_threshold_percent > 100.0) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  iguana::jvalue envelope;
  iguana::parse(envelope, result_json);
  const auto *pair_runs_value = member(envelope, "pair_runs");
  if (pair_runs_value == nullptr || !pair_runs_value->is_array()) {
    return NKB_STATUS_INVALID_VALUE;
  }
  const auto pair_runs = std::get<iguana::jarray>(*pair_runs_value);
  if (pair_runs.size() != 1) {
    return NKB_STATUS_INVALID_VALUE;
  }
  const auto *result = member(pair_runs.front(), "result");
  const auto *orders_value = result == nullptr ? nullptr
                                                : member(*result, "order_history");
  if (orders_value == nullptr || !orders_value->is_array()) {
    return NKB_STATUS_INVALID_VALUE;
  }
  const auto orders = std::get<iguana::jarray>(*orders_value);
  return monte_carlo_from_orders(
      orders, simulation_count, requested_trades_per_simulation,
      actual_trades_per_simulation, method, risk_model, initial_capital,
      drawdown_threshold_percent, random_seed, output, summary,
      final_equity_histogram, maximum_drawdown_percent_histogram);
}

std::int32_t monte_carlo_from_persisted_overall_result(
    std::string_view persisted_results_json,
    std::string_view configuration_json, std::string_view market_type_name,
    std::uint64_t simulation_count,
    std::uint64_t requested_trades_per_simulation,
    std::uint64_t &actual_trades_per_simulation, std::int32_t method,
    std::int32_t risk_model, double initial_capital,
    double drawdown_threshold_percent, std::uint32_t random_seed,
    NkbMonteCarloResult *output, NkbMonteCarloSummary &summary,
    NkbMonteCarloHistogramBin *final_equity_histogram,
    NkbMonteCarloHistogramBin *maximum_drawdown_percent_histogram) {
  if (persisted_results_json.empty() || configuration_json.empty() ||
      market_type_name.empty() || output == nullptr ||
      final_equity_histogram == nullptr ||
      maximum_drawdown_percent_histogram == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  if (simulation_count == 0 || simulation_count > 10'000 ||
      requested_trades_per_simulation > 10'000 ||
      !finite(drawdown_threshold_percent) || drawdown_threshold_percent < 0.0 ||
      drawdown_threshold_percent > 100.0) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  const auto combined = combine_persisted_overall_evaluation(
      std::string(persisted_results_json), configuration_json,
      market_type_name);
  iguana::jvalue envelope;
  iguana::parse(envelope, combined);
  const auto *result = member(envelope, "result");
  const auto *orders_value =
      result == nullptr ? nullptr : member(*result, "order_history");
  if (orders_value == nullptr || !orders_value->is_array()) {
    return NKB_STATUS_INVALID_VALUE;
  }
  return monte_carlo_from_orders(
      std::get<iguana::jarray>(*orders_value), simulation_count,
      requested_trades_per_simulation, actual_trades_per_simulation, method,
      risk_model, initial_capital, drawdown_threshold_percent, random_seed,
      output, summary, final_equity_histogram,
      maximum_drawdown_percent_histogram);
}

} // namespace nikaido::evaluation
