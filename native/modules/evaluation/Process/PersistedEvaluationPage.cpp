#include "PersistedEvaluationPage.hpp"
#include "PerformanceMetrics.hpp"
#include "shared/json/SimdJsonParser.hpp"

#include <iguana/json_reader.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace nikaido::evaluation {
namespace {

using Object = iguana::jobject;
using Array = iguana::jarray;
using Value = iguana::jvalue;

const Value *member(const Value &value, std::string_view key) {
  if (!value.is_object()) {
    return nullptr;
  }
  const auto &fields = std::get<Object>(value);
  const auto found = fields.find(std::string(key));
  return found == fields.end() ? nullptr : &found->second;
}

Value *member(Value &value, std::string_view key) {
  if (!value.is_object()) {
    return nullptr;
  }
  auto &fields = std::get<Object>(value);
  const auto found = fields.find(std::string(key));
  return found == fields.end() ? nullptr : &found->second;
}

const Array &array(const Value *value, std::string_view field) {
  if (value == nullptr || !value->is_array()) {
    throw std::invalid_argument("Persisted evaluation field is not an array: " +
                                std::string(field));
  }
  return std::get<Array>(*value);
}

Array &array(Value *value, std::string_view field) {
  if (value == nullptr || !value->is_array()) {
    throw std::invalid_argument("Persisted evaluation field is not an array: " +
                                std::string(field));
  }
  return std::get<Array>(*value);
}

double number(const Value *value, double fallback = 0.0) {
  if (value == nullptr || value->is_null()) {
    return fallback;
  }
  if (!value->is_number()) {
    throw std::invalid_argument(
        "Persisted evaluation contains an invalid number.");
  }
  const auto result = value->is_int() ? static_cast<double>(value->get<int>())
                                      : value->get<double>();
  if (!std::isfinite(result)) {
    throw std::invalid_argument(
        "Persisted evaluation contains a non-finite number.");
  }
  return result;
}

std::string text(const Value *value, std::string_view fallback = {}) {
  if (value == nullptr || value->is_null()) {
    return std::string(fallback);
  }
  if (!value->is_string()) {
    throw std::invalid_argument("Persisted evaluation contains invalid text.");
  }
  return value->get<std::string>();
}

bool flag(const Value *value) {
  return value != nullptr && value->is_bool() && value->get<bool>();
}

void append_string(std::string_view value, std::string &output) {
  constexpr std::string_view hex = "0123456789abcdef";
  output.push_back('"');
  for (const auto raw : value) {
    const auto character = static_cast<unsigned char>(raw);
    switch (character) {
    case '"':
      output += "\\\"";
      break;
    case '\\':
      output += "\\\\";
      break;
    case '\b':
      output += "\\b";
      break;
    case '\f':
      output += "\\f";
      break;
    case '\n':
      output += "\\n";
      break;
    case '\r':
      output += "\\r";
      break;
    case '\t':
      output += "\\t";
      break;
    default:
      if (character < 0x20) {
        output += "\\u00";
        output.push_back(hex[character >> 4]);
        output.push_back(hex[character & 0x0f]);
      } else {
        output.push_back(static_cast<char>(character));
      }
    }
  }
  output.push_back('"');
}

void append_json(const Value &value, std::string &output) {
  if (value.index() == 0 || value.is_null()) {
    output += "null";
  } else if (value.is_bool()) {
    output += value.get<bool>() ? "true" : "false";
  } else if (value.is_int()) {
    output += std::to_string(value.get<int>());
  } else if (value.is_double()) {
    const auto number_value = value.get<double>();
    if (!std::isfinite(number_value)) {
      throw std::invalid_argument(
          "Persisted evaluation JSON contains a non-finite number.");
    }
    char buffer[64];
    const auto converted = std::to_chars(
        buffer, buffer + sizeof(buffer), number_value,
        std::chars_format::general, std::numeric_limits<double>::max_digits10);
    if (converted.ec != std::errc{}) {
      throw std::runtime_error("Unable to serialize evaluation page JSON.");
    }
    output.append(buffer, converted.ptr);
  } else if (value.is_string()) {
    append_string(value.get<std::string>(), output);
  } else if (value.is_string_view()) {
    append_string(value.get<std::string_view>(), output);
  } else if (value.is_array()) {
    output.push_back('[');
    bool first = true;
    std::size_t item_index = 0;
    for (const auto &item : std::get<Array>(value)) {
      if (item.valueless_by_exception()) {
        throw std::invalid_argument("Invalid array value at index " +
                                    std::to_string(item_index));
      }
      if (!first)
        output.push_back(',');
      first = false;
      append_json(item, output);
      ++item_index;
    }
    output.push_back(']');
  } else if (value.is_object()) {
    output.push_back('{');
    bool first = true;
    for (const auto &[key, item] : std::get<Object>(value)) {
      if (item.valueless_by_exception()) {
        throw std::invalid_argument("Invalid object value at key " + key);
      }
      if (!first)
        output.push_back(',');
      first = false;
      append_string(key, output);
      output.push_back(':');
      append_json(item, output);
    }
    output.push_back('}');
  } else {
    throw std::invalid_argument(
        "Persisted evaluation contains an unsupported JSON value at index " +
        std::to_string(value.index()) + ".");
  }
}

struct Movement {
  std::string date;
  std::size_t order_index{};
  std::size_t fill_index{};
  double capital{};
};

std::vector<Movement> movements(const Array &orders) {
  std::vector<Movement> result;
  for (std::size_t order_index = 0; order_index < orders.size();
       ++order_index) {
    const auto &order = orders[order_index];
    if (flag(member(order, "portfolio_entry_rejected"))) {
      continue;
    }
    const auto *fills = member(order, "exit_fills");
    if (fills != nullptr && fills->is_array() &&
        !std::get<Array>(*fills).empty()) {
      const auto &exit_fills = std::get<Array>(*fills);
      for (std::size_t fill_index = 0; fill_index < exit_fills.size();
           ++fill_index) {
        const auto &fill = exit_fills[fill_index];
        const auto *capital = member(fill, "capital_after");
        if (capital != nullptr && !capital->is_null()) {
          result.push_back({text(member(fill, "date")), order_index, fill_index,
                            number(capital)});
        }
      }
    } else if (member(order, "close_date") != nullptr &&
               !member(order, "close_date")->is_null() &&
               member(order, "capital_after_close") != nullptr &&
               !member(order, "capital_after_close")->is_null()) {
      result.push_back({text(member(order, "close_date")), order_index, 0,
                        number(member(order, "capital_after_close"))});
    }
  }
  std::stable_sort(
      result.begin(), result.end(), [](const auto &left, const auto &right) {
        return std::tie(left.date, left.order_index, left.fill_index) <
               std::tie(right.date, right.order_index, right.fill_index);
      });
  return result;
}

std::string decision_date(const Value &decision) {
  const auto *candle = member(decision, "candle");
  return text(candle == nullptr ? nullptr : member(*candle, "price_date"));
}

std::string order_pair(const Value &order, const Value &result) {
  return text(member(order, "pair"), text(member(result, "pair")));
}

Value compact_order(const Value &order) {
  Object projected;
  for (const auto field : {
           "pair", "id", "signal", "open_date", "close_date",
           "entry_price", "entry_price_source", "stop_loss",
           "closest_to_stop_loss", "take_profit", "closest_to_take_profit",
           "risk_amount", "capital_at_open", "requested_risk_amount",
           "position_size", "requested_position_size", "strategy_quantity",
           "quantity_unit", "quantity_multiplier", "remaining_position_size",
           "remaining_entry_quantity", "profit_loss", "realized_profit_loss",
           "capital_after_close", "close_price", "close_reason",
           "portfolio_entry_rejected"}) {
    if (const auto *value = member(order, field); value != nullptr) {
      projected.emplace(field, *value);
    }
  }

  Array exit_fills;
  const auto *source_fills = member(order, "exit_fills");
  if (source_fills != nullptr && source_fills->is_array() &&
      !std::get<Array>(*source_fills).empty()) {
    const auto &last_fill = std::get<Array>(*source_fills).back();
    Object fill;
    for (const auto field : {"date", "capital_after"}) {
      if (const auto *value = member(last_fill, field); value != nullptr) {
        fill.emplace(field, *value);
      }
    }
    exit_fills.emplace_back(std::move(fill));
  }
  projected.emplace("exit_fills", Value(std::move(exit_fills)));

  return Value(std::move(projected));
}

Value page_array(const std::vector<const Value *> &values, std::uint32_t page,
                 std::uint32_t page_size, std::string_view label,
                 bool compact_orders = false) {
  const auto offset = static_cast<std::uint64_t>(page - 1) * page_size;
  Array data;
  if (offset < values.size()) {
    const auto end = std::min<std::uint64_t>(values.size(), offset + page_size);
    data.reserve(static_cast<std::size_t>(end - offset));
    for (auto index = offset; index < end; ++index) {
      if (values[static_cast<std::size_t>(index)]->valueless_by_exception()) {
        throw std::invalid_argument("Invalid source " + std::string(label) +
                                    " page value at index " +
                                    std::to_string(index));
      }
      const auto &value = *values[static_cast<std::size_t>(index)];
      data.push_back(compact_orders ? compact_order(value) : value);
    }
  }
  Object object;
  object.emplace("data", Value(std::move(data)));
  object.emplace("total", Value(static_cast<int>(values.size())));
  object.emplace("current_page", Value(static_cast<int>(page)));
  object.emplace("per_page", Value(static_cast<int>(page_size)));
  object.emplace("last_page",
                 Value(static_cast<int>(std::max<std::uint64_t>(
                     1, (values.size() + page_size - 1) / page_size))));
  return Value(std::move(object));
}

std::string coordinate(double value) {
  char buffer[64];
  const auto converted = std::to_chars(buffer, buffer + sizeof(buffer), value,
                                       std::chars_format::fixed, 2);
  if (converted.ec != std::errc{}) {
    throw std::runtime_error("Unable to serialize chart coordinate.");
  }
  return std::string(buffer, converted.ptr);
}

} // namespace

std::string build_persisted_evaluation_page(std::string_view evaluation_json,
                                            std::uint32_t page,
                                            std::uint32_t page_size,
                                            std::uint32_t cluster_count,
                                            std::uint32_t selected_cluster) {
  Value evaluation;
  evaluation = nikaido::json::parse_persisted_json(evaluation_json);
  return build_persisted_evaluation_page_from_value(
    std::move(evaluation), page, page_size, cluster_count, selected_cluster);
}

std::string build_persisted_evaluation_page_from_value(
  Value evaluation, std::uint32_t page, std::uint32_t page_size,
  std::uint32_t cluster_count, std::uint32_t selected_cluster) {
  if (page == 0 || page_size == 0 || page_size > 50 || cluster_count > 10 ||
      (cluster_count != 0 &&
       (selected_cluster == 0 || selected_cluster > cluster_count))) {
    throw std::invalid_argument(
        "Persisted evaluation page options are invalid.");
  }

  if (member(evaluation, "result") == nullptr) {
    auto &pair_runs = array(member(evaluation, "pair_runs"), "pair_runs");
    if (pair_runs.size() != 1) {
      throw std::invalid_argument(
          "Persisted pair evaluation must contain exactly one pair run.");
    }
    auto *pair_result = member(pair_runs.front(), "result");
    if (pair_result == nullptr || !pair_result->is_object()) {
      throw std::invalid_argument("Persisted pair result is missing.");
    }
    NkbEvaluationMetricsOutput metrics{};
    if (calculate_persisted_pair_metrics_from_envelope(evaluation, metrics) !=
        NKB_STATUS_OK) {
      throw std::invalid_argument(
          "Persisted pair performance metrics are invalid.");
    }
    Object metric_object{
        {"hasProfitFactor", Value(metrics.has_profit_factor == 1)},
        {"profitFactor", metrics.has_profit_factor == 1
                             ? (std::isfinite(metrics.profit_factor)
                                    ? Value(metrics.profit_factor)
                                    : Value(nullptr))
                             : Value(nullptr)},
        {"closedTradeCount",
         Value(static_cast<int>(metrics.closed_trade_count))},
        {"averageDrawdownPercent", Value(metrics.average_drawdown_percent)},
        {"maximumDrawdownPercent", Value(metrics.maximum_drawdown_percent)},
        {"medianDrawdownPercent", Value(metrics.median_drawdown_percent)}};
    Value normalized_result = std::move(*pair_result);
    if (member(normalized_result, "pair") == nullptr) {
      const auto pair_name = member(pair_runs.front(), "pair_name");
      if (pair_name != nullptr) {
        std::get<Object>(normalized_result).emplace("pair", *pair_name);
      }
    }
    Object normalized{{"result", std::move(normalized_result)},
                      {"performance_metrics", Value(std::move(metric_object))},
                      {"successful_pair_count", Value(1)}};
    evaluation = Value(std::move(normalized));
  }
  auto *result_ptr = member(evaluation, "result");
  const auto *performance_metrics = member(evaluation, "performance_metrics");
  if (result_ptr == nullptr || !result_ptr->is_object() ||
      performance_metrics == nullptr || !performance_metrics->is_object()) {
    throw std::invalid_argument("Persisted evaluation result is missing.");
  }
  const auto &result = *result_ptr;
  const auto &orders = array(member(result, "order_history"), "order_history");
  const auto &decisions = array(member(result, "results"), "results");
  for (std::size_t index = 0; index < decisions.size(); ++index) {
    if (decisions[index].valueless_by_exception()) {
      throw std::invalid_argument("Parsed decision is invalid at index " +
                                  std::to_string(index));
    }
  }
  for (std::size_t index = 0; index < orders.size(); ++index) {
    if (orders[index].valueless_by_exception()) {
      throw std::invalid_argument("Parsed order is invalid at index " +
                                  std::to_string(index));
    }
  }
  const auto *cash_flows_value = member(result, "cash_flows");
  const auto cash_flow_count =
      cash_flows_value != nullptr && cash_flows_value->is_array()
          ? std::get<Array>(*cash_flows_value).size()
          : 0;
  const auto initial_capital = number(member(result, "initial_capital"));
  const auto all_movements = movements(orders);

  std::size_t decision_start = 0;
  std::size_t decision_end = decisions.size();
  if (cluster_count != 0) {
    decision_start = static_cast<std::size_t>(
        (static_cast<std::uint64_t>(selected_cluster - 1) * decisions.size()) /
        cluster_count);
    decision_end = static_cast<std::size_t>(
        (static_cast<std::uint64_t>(selected_cluster) * decisions.size()) /
        cluster_count);
  }
  std::vector<const Value *> selected_decisions;
  selected_decisions.reserve(decision_end - decision_start);
  for (auto index = decision_start; index < decision_end; ++index) {
    selected_decisions.push_back(&decisions[index]);
  }

  std::string first_date;
  std::string last_date;
  if (!selected_decisions.empty()) {
    first_date = decision_date(*selected_decisions.front());
    last_date = decision_date(*selected_decisions.back());
  }
  std::vector<const Value *> selected_orders;
  std::vector<const Value *> accepted_orders;
  std::vector<const Value *> rejected_orders;
  std::uint64_t closed_count = 0;
  double total_cost = 0.0;
  std::map<std::string, double> cost_totals;
  for (const auto &order : orders) {
    if (flag(member(order, "portfolio_entry_rejected"))) {
      rejected_orders.push_back(&order);
    } else {
      accepted_orders.push_back(&order);
    }
    if (member(order, "close_date") != nullptr &&
        !member(order, "close_date")->is_null()) {
      ++closed_count;
    }
    const auto *costs = member(order, "trade_costs");
    if (costs != nullptr && costs->is_object()) {
      for (const auto &[name, value] : std::get<Object>(*costs)) {
        const auto amount = number(&value);
        cost_totals[name] += amount;
        total_cost += amount;
      }
    }
    bool included = cluster_count == 0;
    if (cluster_count != 0 && !first_date.empty()) {
      const auto open_date = text(member(order, "open_date"));
      included = open_date >= first_date && open_date <= last_date;
      const auto *fills = member(order, "exit_fills");
      if (fills != nullptr && fills->is_array()) {
        for (const auto &fill : std::get<Array>(*fills)) {
          const auto date = text(member(fill, "date"));
          included = included ||
                     (!date.empty() && date >= first_date && date <= last_date);
        }
      }
    }
    if (included) {
      selected_orders.push_back(&order);
    }
  }

  std::vector<const Value *> displayed_orders;
  displayed_orders.reserve(selected_orders.size());
  for (const auto *order : selected_orders) {
    if (!flag(member(*order, "portfolio_entry_rejected"))) {
      displayed_orders.push_back(order);
    }
  }

  std::vector<Value> rejected_details;
  std::uint64_t shared_rejected_count = 0;
  std::uint64_t engine_rejected_count = 0;
  for (const auto *order : rejected_orders) {
    ++shared_rejected_count;
    Object detail;
    detail.emplace("pair", Value(order_pair(*order, result)));
    detail.emplace("order_id", member(*order, "id") == nullptr
                                   ? Value(nullptr)
                                   : *member(*order, "id"));
    detail.emplace("date", Value(text(member(*order, "open_date"))));
    detail.emplace("signal", Value(text(member(*order, "signal"), "unknown")));
    const auto *quantity = member(*order, "requested_position_size");
    detail.emplace("quantity",
                   quantity == nullptr ? Value(nullptr) : *quantity);
    detail.emplace("quantity_unit",
                   Value(text(member(*order, "quantity_unit"), "units")));
    detail.emplace("reason",
                   Value(text(member(*order, "portfolio_rejection_reason"),
                              text(member(*order, "close_reason"),
                                   "shared_capital_rejected"))));
    detail.emplace("source", Value("shared_portfolio"));
    rejected_details.emplace_back(std::move(detail));
  }
  std::set<std::string> candles;
  for (std::size_t decision_index = 0; decision_index < decisions.size();
       ++decision_index) {
    const auto &decision = decisions[decision_index];
    const auto date = decision_date(decision);
    const auto pair =
        text(member(decision, "pair"), text(member(result, "pair")));
    auto key = pair;
    key.push_back('\0');
    key += date.empty() ? "decision-" + std::to_string(decision_index) : date;
    candles.insert(std::move(key));
    if (text(member(decision, "entry_order_status")) == "rejected") {
      ++engine_rejected_count;
      Object detail;
      detail.emplace("pair", Value(pair));
      detail.emplace("order_id", Value(nullptr));
      detail.emplace("date", Value(date));
      detail.emplace("signal",
                     Value(text(member(decision, "signal"), "unknown")));
      const auto *quantity = member(decision, "quantity");
      detail.emplace("quantity",
                     quantity == nullptr ? Value(nullptr) : *quantity);
      detail.emplace("quantity_unit",
                     Value(text(member(decision, "quantity_unit"), "units")));
      detail.emplace("reason",
                     Value(text(member(decision, "entry_rejection_reason"),
                                "engine_rejected")));
      detail.emplace("source", Value("engine"));
      rejected_details.emplace_back(std::move(detail));
    }
  }
  std::stable_sort(rejected_details.begin(), rejected_details.end(),
                   [](const Value &left, const Value &right) {
                     return std::tuple{text(member(left, "date")),
                                       text(member(left, "pair")),
                                       text(member(left, "source"))} <
                            std::tuple{text(member(right, "date")),
                                       text(member(right, "pair")),
                                       text(member(right, "source"))};
                   });
  std::vector<const Value *> rejected_detail_refs;
  rejected_detail_refs.reserve(rejected_details.size());
  for (const auto &detail : rejected_details) {
    rejected_detail_refs.push_back(&detail);
  }

  double capital_start = initial_capital;
  if (cluster_count != 0 && !first_date.empty()) {
    for (const auto &movement : all_movements) {
      if (movement.date < first_date)
        capital_start = movement.capital;
    }
  }
  std::vector<Movement> cluster_movements;
  for (const auto &movement : all_movements) {
    const auto &source_order = orders[movement.order_index];
    bool selected = cluster_count == 0;
    if (cluster_count != 0) {
      selected = std::find(selected_orders.begin(), selected_orders.end(),
                           &source_order) != selected_orders.end();
    }
    if (selected)
      cluster_movements.push_back(movement);
  }
  std::vector<double> capital_series{capital_start};
  for (const auto &movement : cluster_movements) {
    capital_series.push_back(movement.capital);
  }
  const auto capital_end = capital_series.back();
  const auto [minimum_it, maximum_it] =
      std::minmax_element(capital_series.begin(), capital_series.end());
  const auto capital_minimum = *minimum_it;
  const auto capital_maximum = *maximum_it;
  const auto range = std::max(capital_maximum - capital_minimum, 1.0);
  std::string chart_points;
  const auto points_count = std::min<std::size_t>(capital_series.size(), 50);
  for (std::size_t point = 0; point < points_count; ++point) {
    const auto index = points_count == 1 ? std::size_t{0}
                                         : point * (capital_series.size() - 1) /
                                               (points_count - 1);
    if (!chart_points.empty())
      chart_points.push_back(' ');
    const auto x =
        capital_series.size() == 1
            ? 24.0
            : 24.0 + 592.0 * index /
                         static_cast<double>(capital_series.size() - 1);
    const auto y =
        12.0 + 150.0 * (capital_maximum - capital_series[index]) / range;
    chart_points += coordinate(x) + "," + coordinate(y);
  }
  if (capital_series.size() == 1)
    chart_points +=
        " 616.00," +
        coordinate(162.0 - 150.0 * (capital_start - capital_minimum) / range);

  std::uint64_t cluster_order_count = 0;
  std::uint64_t cluster_closed_count = 0;
  std::uint64_t cluster_wins = 0;
  std::uint64_t cluster_losses = 0;
  double net_profit_loss = 0.0;
  for (const auto *order : selected_orders) {
    if (flag(member(*order, "portfolio_entry_rejected")))
      continue;
    ++cluster_order_count;
    const auto *close_date = member(*order, "close_date");
    if (close_date != nullptr && !close_date->is_null()) {
      ++cluster_closed_count;
      const auto pnl = number(member(*order, "profit_loss"));
      if (pnl > 0)
        ++cluster_wins;
      if (pnl < 0)
        ++cluster_losses;
    }
    net_profit_loss += number(member(*order, "realized_profit_loss"),
                              number(member(*order, "profit_loss")));
  }

  Object costs;
  for (const auto &[name, amount] : cost_totals) {
    costs.emplace(name, Value(amount));
  }
  Object summary{
      {"orders", Value(static_cast<int>(cluster_order_count))},
      {"closed", Value(static_cast<int>(cluster_closed_count))},
      {"wins", Value(static_cast<int>(cluster_wins))},
      {"losses", Value(static_cast<int>(cluster_losses))},
      {"win_rate", Value(cluster_closed_count == 0
                             ? 0.0
                             : static_cast<double>(cluster_wins) * 100.0 /
                                   static_cast<double>(cluster_closed_count))},
      {"net_profit_loss", Value(net_profit_loss)},
      {"capital_start", Value(capital_start)},
      {"capital_end", Value(capital_end)}};
  Object chart{{"points", Value(chart_points)},
               {"minimum", Value(capital_minimum)},
               {"maximum", Value(capital_maximum)},
               {"start", Value(capital_start)},
               {"end", Value(capital_end)}};

  auto order_page =
      page_array(displayed_orders, page, page_size, "orders", true);
  auto decision_page =
      page_array(selected_decisions, page, page_size, "decisions");
  auto rejected_page =
      page_array(rejected_detail_refs, page, page_size, "rejected orders");
  auto &result_object = std::get<Object>(*result_ptr);
  result_object.erase("order_history");
  result_object.erase("results");
  result_object.erase("cash_flows");

  Object output{
      {"result", *result_ptr},
      {"performance_metrics", *performance_metrics},
      {"successful_pair_count",
       member(evaluation, "successful_pair_count") == nullptr
           ? Value(nullptr)
           : *member(evaluation, "successful_pair_count")},
      {"orders", std::move(order_page)},
      {"decisions", std::move(decision_page)},
      {"rejected_orders", std::move(rejected_page)},
      {"order_count", Value(static_cast<int>(displayed_orders.size()))},
      {"opened_order_count", Value(static_cast<int>(accepted_orders.size()))},
      {"closed_order_count", Value(static_cast<int>(closed_count))},
      {"engine_rejected_order_count",
       Value(static_cast<int>(engine_rejected_count))},
      {"shared_rejected_order_count",
       Value(static_cast<int>(shared_rejected_count))},
      {"evaluated_candle_count", Value(static_cast<int>(candles.size()))},
      {"cash_flow_count", Value(static_cast<int>(cash_flow_count))},
      {"trade_cost_totals", Value(std::move(costs))},
      {"total_additional_trade_costs", Value(total_cost)},
      {"cluster_count", cluster_count == 0
                            ? Value(nullptr)
                            : Value(static_cast<int>(cluster_count))},
      {"selected_cluster", cluster_count == 0
                               ? Value(nullptr)
                               : Value(static_cast<int>(selected_cluster))},
      {"cluster_analysis", Value(std::move(summary))},
      {"capital_chart", Value(std::move(chart))}};
  std::string response;
  append_json(Value(std::move(output)), response);
  return response;
}

} // namespace nikaido::evaluation
