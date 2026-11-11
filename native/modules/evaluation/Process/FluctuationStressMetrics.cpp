#include "FluctuationStressMetrics.hpp"

#include <iguana/json_reader.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace nikaido::evaluation {
namespace {

constexpr std::size_t metric_count = 25;
constexpr std::size_t max_items = 100'000'000;

struct Trade {
  double entry_price{};
  double stop_loss{};
  double position_size{};
  double pnl_multiplier{1.0};
  double close_price{};
  double profit_loss{};
  double closed_position_size{};
  double extreme_price{};
  bool has_close_date{};
  bool has_close_price{};
  bool has_profit_loss{};
  bool has_closed_position_size{};
  bool has_extreme{};
  bool rejected{};
  bool is_long{};
  std::string close_reason;
  std::string quote;
};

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
  return std::isfinite(result);
}

bool required_number(const iguana::jvalue &value, std::string_view key,
                     double &result) {
  return numeric_value(member(value, key), result);
}

bool string_value(const iguana::jvalue *value, std::string &result) {
  if (value == nullptr || !value->is_string()) {
    return false;
  }
  result = value->get<std::string>();
  return true;
}

std::string quote_from_pair(const std::string &pair) {
  const auto separator = pair.find('/');
  if (separator == std::string::npos) {
    return {};
  }
  if (separator == 0 || separator + 1 >= pair.size() ||
      pair.find('/', separator + 1) != std::string::npos) {
    return {};
  }
  return pair.substr(separator + 1);
}

bool is_jpy_quote(std::string quote) {
  std::transform(quote.begin(), quote.end(), quote.begin(),
                 [](unsigned char character) {
                   return static_cast<char>(std::toupper(character));
                 });
  return quote == "JPY";
}

bool extreme_price(const iguana::jvalue *value, double &price) {
  if (value == nullptr || value->is_null()) {
    return false;
  }
  if (!value->is_object() ||
      !required_number(*value, "price", price)) {
    return false;
  }
  return true;
}

bool parse_trade(const iguana::jvalue &value, Trade &trade) {
  if (!value.is_object()) {
    return false;
  }
  const auto *rejected = member(value, "portfolio_entry_rejected");
  if (rejected != nullptr && !rejected->is_bool()) {
    return false;
  }
  trade.rejected = rejected != nullptr && rejected->get<bool>();
  if (trade.rejected) {
    return true;
  }

  std::string signal;
  if (!string_value(member(value, "signal"), signal) ||
      (signal != "long" && signal != "short") ||
      !required_number(value, "entry_price", trade.entry_price) ||
      !required_number(value, "stop_loss", trade.stop_loss) ||
      !required_number(value, "position_size", trade.position_size) ||
      trade.position_size <= 0.0) {
    return false;
  }
  trade.is_long = signal == "long";

  const auto *multiplier = member(value, "pnl_multiplier");
  if (multiplier != nullptr &&
      !numeric_value(multiplier, trade.pnl_multiplier)) {
    return false;
  }
  if (trade.pnl_multiplier <= 0.0) {
    return false;
  }

  const auto *closed = member(value, "close_date");
  if (closed != nullptr && !closed->is_null() && !closed->is_string()) {
    return false;
  }
  trade.has_close_date = closed != nullptr && !closed->is_null();
  if (!string_value(member(value, "close_reason"), trade.close_reason) &&
      member(value, "close_reason") != nullptr &&
      !member(value, "close_reason")->is_null()) {
    return false;
  }

  const auto *close_price = member(value, "close_price");
  if (close_price != nullptr && !close_price->is_null()) {
    trade.has_close_price = numeric_value(close_price, trade.close_price);
    if (!trade.has_close_price) {
      return false;
    }
  }
  const auto *profit_loss = member(value, "profit_loss");
  if (profit_loss != nullptr && !profit_loss->is_null()) {
    trade.has_profit_loss = numeric_value(profit_loss, trade.profit_loss);
    if (!trade.has_profit_loss) {
      return false;
    }
  }
  const auto *closed_size = member(value, "closed_position_size");
  if (closed_size != nullptr && !closed_size->is_null()) {
    trade.has_closed_position_size =
        numeric_value(closed_size, trade.closed_position_size);
    if (!trade.has_closed_position_size ||
        trade.closed_position_size < 0.0) {
      return false;
    }
  }

  const auto *pair = member(value, "pair");
  if (pair != nullptr && !pair->is_null()) {
    std::string pair_name;
    if (!string_value(pair, pair_name)) {
      return false;
    }
    trade.quote = quote_from_pair(pair_name);
    if (pair_name.find('/') != std::string::npos && trade.quote.empty()) {
      return false;
    }
  }

  const bool baseline_profit =
      trade.has_profit_loss && trade.profit_loss > 0.0;
  const auto *extreme =
      member(value, baseline_profit ? "adverse_extreme" : "favorable_extreme");
  if (extreme != nullptr && !extreme->is_null()) {
    if (!extreme_price(extreme, trade.extreme_price)) {
      return false;
    }
    trade.has_extreme = true;
  } else {
    const auto *fallback = member(
        value, baseline_profit ? "closest_to_stop_loss"
                               : "closest_to_take_profit");
    if (fallback != nullptr && !fallback->is_null()) {
      if (!extreme_price(fallback, trade.extreme_price)) {
        return false;
      }
      trade.has_extreme = true;
    }
  }
  return true;
}

struct Metrics {
  std::array<double, metric_count> values{};
  bool has_profit_factor{};
};

Metrics calculate_metrics(const std::vector<Trade> &trades,
                          double initial_capital) {
  Metrics metrics;
  double gross_profit = 0.0;
  double gross_loss = 0.0;
  double capital = initial_capital;
  double peak_capital = initial_capital;

  for (const auto &trade : trades) {
    if (trade.rejected || !trade.has_close_date || !trade.has_profit_loss) {
      continue;
    }
    const auto profit_loss = trade.profit_loss;
    metrics.values[0] += profit_loss;
    if (profit_loss > 0.0) {
      gross_profit += profit_loss;
      metrics.values[9] += 1.0;
    } else if (profit_loss < 0.0) {
      gross_loss -= profit_loss;
      metrics.values[10] += 1.0;
    } else {
      metrics.values[11] += 1.0;
    }
    ++metrics.values[4];

    const auto &reason = trade.close_reason;
    if (reason == "stop_loss") {
      ++metrics.values[5];
    } else if (reason == "take_profit") {
      ++metrics.values[6];
    } else if (reason == "stress_test") {
      ++metrics.values[7];
    } else {
      ++metrics.values[8];
    }
    if (reason == "stress_test") {
      if (profit_loss > 0.0) {
        ++metrics.values[12];
      } else if (profit_loss < 0.0) {
        ++metrics.values[13];
      } else {
        ++metrics.values[14];
      }
    }

    capital += profit_loss;
    peak_capital = std::max(peak_capital, capital);
    metrics.values[3] = std::max(metrics.values[3], peak_capital - capital);
  }

  const auto count = metrics.values[4];
  metrics.values[1] = count > 0.0 ? metrics.values[0] / count : 0.0;
  if (gross_loss > 0.0) {
    metrics.has_profit_factor = true;
    metrics.values[2] = gross_profit / gross_loss;
  } else if (gross_profit == 0.0) {
    metrics.has_profit_factor = true;
    metrics.values[2] = 0.0;
  }
  for (std::size_t index = 15; index < metric_count; ++index) {
    const auto denominator =
        index >= 22 ? metrics.values[7] : metrics.values[4];
    const auto numerator = metrics.values[index - 10];
    metrics.values[index] =
        denominator > 0.0 ? numerator / denominator * 100.0 : 0.0;
  }
  return metrics;
}

} // namespace

std::int32_t calculate_persisted_fluctuation_stress_metrics(
    std::string_view result_json, double stress_parameter,
    NkbPersistedStressMetricsOutput &output) {
  output = {};
  if (result_json.empty() || !std::isfinite(stress_parameter) ||
      stress_parameter < 0.0) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  iguana::jvalue envelope;
  iguana::parse(envelope, result_json);
  iguana::jvalue normalized = envelope;
  if (member(normalized, "pair_runs") == nullptr) {
    const auto *overall_result = member(normalized, "result");
    if (overall_result == nullptr || !overall_result->is_object()) {
      return NKB_STATUS_INVALID_VALUE;
    }
    iguana::jobject pair_record;
    pair_record.emplace("result", *overall_result);
    iguana::jarray pair_records;
    pair_records.emplace_back(std::move(pair_record));
    iguana::jobject pair_envelope;
    pair_envelope.emplace("pair_runs", std::move(pair_records));
    normalized = iguana::jvalue(std::move(pair_envelope));
  }
  const auto *pair_runs_value = member(normalized, "pair_runs");
  if (pair_runs_value == nullptr || !pair_runs_value->is_array()) {
    return NKB_STATUS_INVALID_VALUE;
  }
  const auto &pair_runs = pair_runs_value->get<iguana::jarray>();
  if (pair_runs.size() != 1) {
    return NKB_STATUS_INVALID_VALUE;
  }
  const auto *result = member(pair_runs.front(), "result");
  double initial_capital{};
  if (result == nullptr || !required_number(*result, "initial_capital",
                                            initial_capital) ||
      initial_capital <= 0.0) {
    return NKB_STATUS_INVALID_VALUE;
  }
  const auto *orders_value = member(*result, "order_history");
  if (orders_value == nullptr || !orders_value->is_array()) {
    return NKB_STATUS_INVALID_VALUE;
  }

  const auto *execution = member(*result, "execution_config");
  double slippage_pips = 0.0;
  double pip_size = 0.0;
  bool slippage_enabled = false;
  if (execution != nullptr && !execution->is_null()) {
    if (!execution->is_object()) {
      return NKB_STATUS_INVALID_VALUE;
    }
    const auto *enabled = member(*execution, "slippage_enabled");
    if (enabled != nullptr && !enabled->is_null()) {
      if (!enabled->is_bool()) {
        return NKB_STATUS_INVALID_VALUE;
      }
      slippage_enabled = enabled->get<bool>();
    }
    const auto *pips = member(*execution, "slippage_pips");
    if (pips != nullptr && !numeric_value(pips, slippage_pips)) {
      return NKB_STATUS_INVALID_VALUE;
    }
    if (slippage_pips < 0.0) {
      return NKB_STATUS_INVALID_VALUE;
    }
    const auto *configured_pip_size =
        member(*execution, "slippage_pip_size");
    if (configured_pip_size != nullptr &&
        numeric_value(configured_pip_size, pip_size) && pip_size <= 0.0) {
      pip_size = 0.0;
    }
  }
  std::string result_pair;
  const auto *result_pair_value = member(*result, "pair");
  if (result_pair_value != nullptr && !result_pair_value->is_null() &&
      !string_value(result_pair_value, result_pair)) {
    return NKB_STATUS_INVALID_VALUE;
  }
  if (result_pair.find('/') != std::string::npos &&
      quote_from_pair(result_pair).empty()) {
    return NKB_STATUS_INVALID_VALUE;
  }
  const auto fallback_quote = quote_from_pair(result_pair);

  const auto &orders = orders_value->get<iguana::jarray>();
  if (orders.size() > max_items) {
    return NKB_STATUS_OVERFLOW;
  }
  std::vector<Trade> baseline_trades;
  std::vector<Trade> scenario_trades;
  baseline_trades.reserve(orders.size());
  scenario_trades.reserve(orders.size());
  for (const auto &order : orders) {
    Trade trade;
    if (!parse_trade(order, trade)) {
      return NKB_STATUS_INVALID_VALUE;
    }
    baseline_trades.push_back(trade);
    if (trade.rejected) {
      scenario_trades.push_back(trade);
      continue;
    }

    if (stress_parameter > 0.0 && trade.has_close_date &&
        trade.has_close_price && trade.has_extreme) {
      const auto excursion = std::abs(trade.entry_price - trade.extreme_price);
      const auto distance = stress_parameter * excursion;
      if (!std::isfinite(distance)) {
        return NKB_STATUS_OVERFLOW;
      }
      const auto direction = trade.is_long ? 1.0 : -1.0;
      const auto stressed_price = trade.close_price - direction * distance;
      if (!std::isfinite(stressed_price)) {
        return NKB_STATUS_OVERFLOW;
      }
      const auto stop_hit =
          direction * (stressed_price - trade.stop_loss) <= 0.0;
      auto resolved_pip_size = pip_size;
      if (resolved_pip_size <= 0.0) {
        const auto quote = trade.quote.empty() ? fallback_quote : trade.quote;
        resolved_pip_size = is_jpy_quote(quote) ? 0.01 : 0.0001;
      }
      const auto slippage =
          slippage_enabled ? slippage_pips * resolved_pip_size : 0.0;
      if (!std::isfinite(slippage)) {
        return NKB_STATUS_OVERFLOW;
      }
      const auto scenario_close_price =
          stop_hit ? trade.stop_loss - direction * slippage : stressed_price;
      const auto exit_delta = scenario_close_price - trade.close_price;
      trade.close_reason = stop_hit ? "stop_loss" : "stress_test";
      if (trade.has_profit_loss) {
        const auto closed_size = trade.has_closed_position_size
                                     ? trade.closed_position_size
                                     : trade.position_size;
        trade.profit_loss += direction * exit_delta * closed_size *
                             trade.pnl_multiplier;
        if (!std::isfinite(trade.profit_loss)) {
          return NKB_STATUS_OVERFLOW;
        }
      }
    }
    scenario_trades.push_back(trade);
  }

  const auto baseline = calculate_metrics(baseline_trades, initial_capital);
  const auto scenario = calculate_metrics(scenario_trades, initial_capital);
  if (!std::all_of(baseline.values.begin(), baseline.values.end(),
                   [](double value) { return std::isfinite(value); }) ||
      !std::all_of(scenario.values.begin(), scenario.values.end(),
                   [](double value) { return std::isfinite(value); })) {
    return NKB_STATUS_OVERFLOW;
  }
  output.baseline.has_profit_factor = baseline.has_profit_factor ? 1 : 0;
  output.scenario.has_profit_factor = scenario.has_profit_factor ? 1 : 0;
  std::copy(baseline.values.begin(), baseline.values.end(),
            output.baseline.values);
  std::copy(scenario.values.begin(), scenario.values.end(),
            output.scenario.values);
  return NKB_STATUS_OK;
}

} // namespace nikaido::evaluation
