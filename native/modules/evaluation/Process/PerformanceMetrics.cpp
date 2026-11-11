#include "PerformanceMetrics.hpp"

#include <iguana/json_reader.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace nikaido::evaluation {
namespace {

constexpr std::uint64_t max_items = 100'000'000;

bool finite(double value) noexcept { return std::isfinite(value); }

bool valid_flag(std::int32_t value) noexcept {
  return value == 0 || value == 1;
}

bool movement_less(const NkbEvaluationMetricsMovement &left,
                   const NkbEvaluationMetricsMovement &right) noexcept {
  if (left.timestamp_micros != right.timestamp_micros) {
    return left.timestamp_micros < right.timestamp_micros;
  }
  if (left.order_index != right.order_index) {
    return left.order_index < right.order_index;
  }
  return left.fill_index < right.fill_index;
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

bool boolean_value(const iguana::jvalue *value, bool default_value = false) {
  return value != nullptr && value->is_bool() ? value->get<bool>()
                                               : default_value;
}

std::int64_t timestamp_micros(const iguana::jvalue *value) {
  if (value == nullptr || !value->is_string()) {
    throw std::invalid_argument("Persisted evaluation timestamp is missing.");
  }
  const auto timestamp = value->get<std::string>();
  if (timestamp.size() < 19 || timestamp[4] != '-' || timestamp[7] != '-' ||
      (timestamp[10] != ' ' && timestamp[10] != 'T') || timestamp[13] != ':' ||
      timestamp[16] != ':') {
    throw std::invalid_argument("Persisted evaluation timestamp is invalid.");
  }

  const auto parse_part = [&timestamp](std::size_t offset,
                                       std::size_t length) {
    int result{};
    const auto parsed =
        std::from_chars(timestamp.data() + offset,
                        timestamp.data() + offset + length, result);
    if (parsed.ec != std::errc{} ||
        parsed.ptr != timestamp.data() + offset + length) {
      throw std::invalid_argument("Persisted evaluation timestamp is invalid.");
    }
    return result;
  };
  const std::chrono::year_month_day date{
      std::chrono::year{parse_part(0, 4)},
      std::chrono::month{static_cast<unsigned>(parse_part(5, 2))},
      std::chrono::day{static_cast<unsigned>(parse_part(8, 2))}};
  if (!date.ok()) {
    throw std::invalid_argument("Persisted evaluation timestamp is invalid.");
  }
  const auto hours = parse_part(11, 2);
  const auto minutes = parse_part(14, 2);
  const auto seconds = parse_part(17, 2);
  if (hours > 23 || minutes > 59 || seconds > 59) {
    throw std::invalid_argument("Persisted evaluation timestamp is invalid.");
  }

  std::int64_t micros = 0;
  if (timestamp.size() > 19 && timestamp[19] == '.') {
    std::size_t digits = 0;
    for (std::size_t index = 20;
         index < timestamp.size() && timestamp[index] >= '0' &&
         timestamp[index] <= '9' && digits < 6;
         ++index, ++digits) {
      micros = micros * 10 + (timestamp[index] - '0');
    }
    while (digits++ < 6) {
      micros *= 10;
    }
  }
  const auto day_time =
      std::chrono::sys_days{date}.time_since_epoch() +
      std::chrono::hours{hours} + std::chrono::minutes{minutes} +
      std::chrono::seconds{seconds};
  return std::chrono::duration_cast<std::chrono::microseconds>(day_time)
             .count() +
         micros;
}

} // namespace

std::int32_t calculate_performance_metrics(
    const NkbEvaluationMetricsInput &input,
    NkbEvaluationMetricsOutput &output) {
  output = {};
  if ((input.trade_count != 0 && input.trades == nullptr) ||
      (input.movement_count != 0 && input.movements == nullptr) ||
      input.trade_count > max_items || input.movement_count > max_items ||
      !finite(input.initial_capital) || input.initial_capital <= 0.0) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  auto gross_profit = 0.0;
  auto gross_loss = 0.0;
  for (std::uint64_t index = 0; index < input.trade_count; ++index) {
    const auto &trade = input.trades[index];
    if (!valid_flag(trade.has_profit_loss) || !valid_flag(trade.is_closed) ||
        !valid_flag(trade.portfolio_entry_rejected) ||
        (trade.has_profit_loss != 0 && !finite(trade.profit_loss))) {
      return NKB_STATUS_INVALID_VALUE;
    }
    if (trade.portfolio_entry_rejected != 0 || trade.is_closed == 0 ||
        trade.has_profit_loss == 0) {
      continue;
    }

    ++output.closed_trade_count;
    if (trade.profit_loss > 0.0) {
      gross_profit += trade.profit_loss;
    } else if (trade.profit_loss < 0.0) {
      gross_loss -= trade.profit_loss;
    }
    if (!finite(gross_profit) || !finite(gross_loss)) {
      return NKB_STATUS_OVERFLOW;
    }
  }

  if (output.closed_trade_count > 0 &&
      (gross_profit > 0.0 || gross_loss > 0.0)) {
    output.has_profit_factor = 1;
    output.profit_factor =
        gross_loss > 0.0 ? gross_profit / gross_loss
                         : std::numeric_limits<double>::infinity();
  }

  std::vector<NkbEvaluationMetricsMovement> movements;
  movements.reserve(static_cast<std::size_t>(input.movement_count));
  for (std::uint64_t index = 0; index < input.movement_count; ++index) {
    const auto &movement = input.movements[index];
    if (!valid_flag(movement.portfolio_entry_rejected) ||
        !finite(movement.capital_after)) {
      return NKB_STATUS_INVALID_VALUE;
    }
    if (movement.portfolio_entry_rejected == 0) {
      movements.push_back(movement);
    }
  }
  std::sort(movements.begin(), movements.end(), movement_less);

  auto peak_capital = input.initial_capital;
  auto drawdown_sum = 0.0;
  std::vector<double> drawdowns;
  drawdowns.reserve(movements.size());
  for (const auto &movement : movements) {
    const auto capital = movement.capital_after;
    if (capital >= peak_capital) {
      peak_capital = capital;
      continue;
    }
    if (peak_capital <= 0.0) {
      continue;
    }
    const auto drawdown =
        (peak_capital - capital) / peak_capital * 100.0;
    if (!finite(drawdown)) {
      return NKB_STATUS_OVERFLOW;
    }
    drawdowns.push_back(drawdown);
    drawdown_sum += drawdown;
    output.maximum_drawdown_percent =
        std::max(output.maximum_drawdown_percent, drawdown);
    if (!finite(drawdown_sum)) {
      return NKB_STATUS_OVERFLOW;
    }
  }

  if (drawdowns.empty()) {
    return NKB_STATUS_OK;
  }
  output.average_drawdown_percent =
      drawdown_sum / static_cast<double>(drawdowns.size());
  std::sort(drawdowns.begin(), drawdowns.end());
  const auto middle = drawdowns.size() / 2;
  output.median_drawdown_percent =
      drawdowns.size() % 2 == 1
          ? drawdowns[middle]
          : (drawdowns[middle - 1] + drawdowns[middle]) / 2.0;

  return NKB_STATUS_OK;
}

std::int32_t calculate_persisted_pair_metrics_from_envelope(
    const iguana::jvalue &envelope, NkbEvaluationMetricsOutput &output) {
  const auto *pair_runs_value = member(envelope, "pair_runs");
  if (pair_runs_value == nullptr || !pair_runs_value->is_array()) {
    return NKB_STATUS_INVALID_VALUE;
  }
  const auto &pair_runs = pair_runs_value->get<iguana::jarray>();
  if (pair_runs.size() != 1) {
    return NKB_STATUS_INVALID_VALUE;
  }
  const auto *root = member(pair_runs.front(), "result");
  if (root == nullptr || !root->is_object()) {
    return NKB_STATUS_INVALID_VALUE;
  }

  const auto *initial_capital_value = member(*root, "initial_capital");
  double initial_capital{};
  if (!numeric_value(initial_capital_value, initial_capital) ||
      initial_capital <= 0.0) {
    return NKB_STATUS_INVALID_VALUE;
  }
  const auto *orders_value = member(*root, "order_history");
  if (orders_value == nullptr || !orders_value->is_array()) {
    return NKB_STATUS_INVALID_VALUE;
  }
  const auto orders = std::get<iguana::jarray>(*orders_value);
  if (orders.size() > max_items) {
    return NKB_STATUS_OVERFLOW;
  }

  std::vector<NkbEvaluationMetricsTrade> trades;
  std::vector<NkbEvaluationMetricsMovement> movements;
  trades.reserve(orders.size());
  for (std::size_t order_index = 0; order_index < orders.size();
       ++order_index) {
    const auto &order = orders[order_index];
    const auto *closed_value = member(order, "close_date");
    const bool closed = closed_value != nullptr && !closed_value->is_null();
    const bool rejected =
        boolean_value(member(order, "portfolio_entry_rejected"));
    double profit_loss{};
    const auto *profit_loss_value = member(order, "profit_loss");
    const bool has_profit_loss =
        numeric_value(profit_loss_value, profit_loss);
    trades.push_back({profit_loss, has_profit_loss ? 1 : 0, closed ? 1 : 0,
                      rejected ? 1 : 0});

    const auto *fills_value = member(order, "exit_fills");
    if (fills_value != nullptr && !fills_value->is_array()) {
      return NKB_STATUS_INVALID_VALUE;
    }
    const auto fills =
        fills_value == nullptr ? iguana::jarray{}
                               : std::get<iguana::jarray>(*fills_value);
    if (!fills.empty()) {
      for (std::size_t fill_index = 0; fill_index < fills.size();
           ++fill_index) {
        double capital_after{};
        if (!numeric_value(member(fills[fill_index], "capital_after"),
                           capital_after)) {
          continue;
        }
        movements.push_back(
            {timestamp_micros(member(fills[fill_index], "date")),
             static_cast<std::uint64_t>(order_index),
             static_cast<std::uint64_t>(fill_index), capital_after,
             rejected ? 1 : 0});
      }
      continue;
    }

    if (closed) {
      double capital_after{};
      if (numeric_value(member(order, "capital_after_close"), capital_after)) {
        movements.push_back(
            {timestamp_micros(closed_value),
             static_cast<std::uint64_t>(order_index), 0, capital_after,
             rejected ? 1 : 0});
      }
    }
  }

  const NkbEvaluationMetricsInput input{
      .trades = trades.data(),
      .trade_count = static_cast<std::uint64_t>(trades.size()),
      .movements = movements.data(),
      .movement_count = static_cast<std::uint64_t>(movements.size()),
      .initial_capital = initial_capital,
  };
  return calculate_performance_metrics(input, output);
}

std::int32_t calculate_persisted_pair_metrics(
    std::string_view results_json, NkbEvaluationMetricsOutput &output) {
  if (results_json.empty()) {
    return NKB_STATUS_INVALID_VALUE;
  }
  iguana::jvalue envelope;
  iguana::parse(envelope, results_json);
  return calculate_persisted_pair_metrics_from_envelope(envelope, output);
}

} // namespace nikaido::evaluation
