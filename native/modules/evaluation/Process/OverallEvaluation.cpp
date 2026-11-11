#include "OverallEvaluation.hpp"
#include "PerformanceMetrics.hpp"
#include "shared/json/SimdJsonParser.hpp"

#include <iguana/json_reader.hpp>
#include <iguana/json_writer.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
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
  const auto &object = std::get<Object>(value);
  const auto found = object.find(std::string(key));
  return found == object.end() ? nullptr : &found->second;
}

Value *member(Value &value, std::string_view key) {
  if (!value.is_object()) {
    return nullptr;
  }
  auto &fields = std::get<Object>(value);
  const auto found = fields.find(std::string(key));
  return found == fields.end() ? nullptr : &found->second;
}

Object &object(Value &value) {
  if (!value.is_object()) {
    throw std::invalid_argument("Persisted evaluation data must be an object.");
  }
  return std::get<Object>(value);
}

Array &array(Value &value) {
  if (!value.is_array()) {
    throw std::invalid_argument("Persisted evaluation data must be an array.");
  }
  return std::get<Array>(value);
}

Array &array(Value *value, std::string_view field) {
  if (value == nullptr || !value->is_array()) {
    throw std::invalid_argument("Persisted evaluation field is not an array: " +
                                std::string(field));
  }
  return std::get<Array>(*value);
}

const Array &array(const Value *value, std::string_view field) {
  if (value == nullptr || !value->is_array()) {
    throw std::invalid_argument("Persisted evaluation field is not an array: " +
                                std::string(field));
  }
  return std::get<Array>(*value);
}

void set(Value &value, std::string_view key, Value replacement) {
  object(value)[std::string(key)] = std::move(replacement);
}

double number(const Value *value, std::string_view field, double fallback) {
  if (value == nullptr || value->is_null()) {
    return fallback;
  }
  if (!value->is_number()) {
    throw std::invalid_argument("Persisted evaluation number is invalid: " +
                                std::string(field));
  }
  const auto result = value->is_int() ? static_cast<double>(value->get<int>())
                                      : value->get<double>();
  if (!std::isfinite(result)) {
    throw std::invalid_argument("Persisted evaluation number is non-finite: " +
                                std::string(field));
  }
  return result;
}

double configuration_number(const Value *value, std::string_view field,
                            double fallback) {
  if (value == nullptr || value->is_null()) {
    return fallback;
  }
  if (!value->is_string()) {
    return number(value, field, fallback);
  }

  const auto encoded = value->get<std::string>();
  double result{};
  const auto converted = std::from_chars(
      encoded.data(), encoded.data() + encoded.size(), result,
      std::chars_format::general);
  if (converted.ec != std::errc{} ||
      converted.ptr != encoded.data() + encoded.size() ||
      !std::isfinite(result)) {
    throw std::invalid_argument("Persisted evaluation number is invalid: " +
                                std::string(field));
  }
  return result;
}

double required_number(const Value &value, std::string_view field) {
  const auto *found = member(value, field);
  if (found == nullptr || found->is_null()) {
    throw std::invalid_argument("Persisted evaluation number is missing: " +
                                std::string(field));
  }
  return number(found, field, 0.0);
}

std::string text(const Value *value, std::string_view field,
                 std::string fallback = {}) {
  if (value == nullptr || value->is_null()) {
    return fallback;
  }
  if (!value->is_string()) {
    throw std::invalid_argument("Persisted evaluation text is invalid: " +
                                std::string(field));
  }
  return value->get<std::string>();
}

bool flag(const Value *value, std::string_view field, bool fallback = false) {
  if (value == nullptr || value->is_null()) {
    return fallback;
  }
  if (!value->is_bool()) {
    throw std::invalid_argument("Persisted evaluation flag is invalid: " +
                                std::string(field));
  }
  return value->get<bool>();
}

bool filter_boolean(const Value *value) {
  if (value == nullptr || value->is_null()) {
    return false;
  }
  if (value->is_bool()) {
    return value->get<bool>();
  }
  if (value->is_number()) {
    return number(value, "boolean configuration", 0.0) != 0.0;
  }
  if (value->is_string()) {
    auto string = value->get<std::string>();
    std::transform(string.begin(), string.end(), string.begin(),
                   [](unsigned char character) {
                     return static_cast<char>(std::tolower(character));
                   });
    return string == "1" || string == "true" || string == "on" ||
           string == "yes";
  }
  return false;
}

Value numeric(double value) { return Value(value); }
Value integer(std::uint64_t value) {
  if (value > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
    return Value(static_cast<double>(value));
  }
  return Value(static_cast<int>(value));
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
  if (value.is_null()) {
    output += "null";
  } else if (value.is_bool()) {
    output += value.get<bool>() ? "true" : "false";
  } else if (value.is_int()) {
    output += std::to_string(value.get<int>());
  } else if (value.is_double()) {
    const auto number_value = value.get<double>();
    if (!std::isfinite(number_value)) {
      throw std::invalid_argument(
          "Overall evaluation produced non-finite JSON.");
    }
    char buffer[64];
    const auto converted = std::to_chars(
        buffer, buffer + sizeof(buffer), number_value,
        std::chars_format::general, std::numeric_limits<double>::max_digits10);
    if (converted.ec != std::errc{}) {
      throw std::runtime_error("Unable to serialize overall evaluation JSON.");
    }
    output.append(buffer, converted.ptr);
  } else if (value.is_string()) {
    append_string(value.get<std::string>(), output);
  } else if (value.is_string_view()) {
    append_string(value.get<std::string_view>(), output);
  } else if (value.is_array()) {
    output.push_back('[');
    bool first = true;
    for (const auto &item : std::get<Array>(value)) {
      if (!first) {
        output.push_back(',');
      }
      first = false;
      append_json(item, output);
    }
    output.push_back(']');
  } else if (value.is_object()) {
    output.push_back('{');
    bool first = true;
    for (const auto &[key, item] : std::get<Object>(value)) {
      if (!first) {
        output.push_back(',');
      }
      first = false;
      append_string(key, output);
      output.push_back(':');
      append_json(item, output);
    }
    output.push_back('}');
  } else {
    throw std::invalid_argument(
        "Overall evaluation contains an undefined JSON value.");
  }
}

std::string order_key(std::uint64_t pair_run_id, std::uint64_t id) {
  return std::to_string(pair_run_id) + "|" + std::to_string(id);
}

std::uint64_t identifier(const Value &value, std::string_view field) {
  const auto parsed = required_number(value, field);
  if (parsed < 1.0 || std::floor(parsed) != parsed ||
      parsed > static_cast<double>(std::numeric_limits<std::uint64_t>::max())) {
    throw std::invalid_argument("Persisted evaluation identifier is invalid: " +
                                std::string(field));
  }
  return static_cast<std::uint64_t>(parsed);
}

double sum_costs(const Value *costs) {
  if (costs == nullptr || costs->is_null()) {
    return 0.0;
  }
  if (!costs->is_object()) {
    throw std::invalid_argument("Persisted trade costs must be an object.");
  }
  double total = 0.0;
  for (const auto &[name, value] : costs->get<Object>()) {
    total += number(&value, name, 0.0);
    if (!std::isfinite(total)) {
      throw std::overflow_error("Persisted trade costs overflowed.");
    }
  }
  return total;
}

std::set<std::string> per_order_cost_components(const Value *configuration) {
  std::set<std::string> result;
  const auto *costs = member(*configuration, "trade_costs");
  if (costs == nullptr || costs->is_null() || !costs->is_object()) {
    return result;
  }
  const auto *enabled = member(*costs, "enabled");
  if (!filter_boolean(enabled)) {
    return result;
  }
  const auto *components = member(*costs, "components");
  if (components == nullptr) {
    components = costs;
  }
  if (!components->is_object()) {
    return result;
  }
  for (const auto &[name, component] : components->get<Object>()) {
    if (filter_boolean(member(component, "enabled")) &&
        text(member(component, "method"), "trade_cost_component.method") ==
            "per_order") {
      result.insert(name);
    }
  }
  return result;
}

struct Order {
  Value value;
  std::string pair;
  std::uint64_t pair_run_id{};
  std::string open_date;
  std::string close_date;
  std::uint64_t id{};
  double requested_size{};
  double requested_risk{};
  double requested_margin{};
  double initial_local_capital{};
  double active_risk{};
  double active_margin{};
  bool rejected{};
};

struct Event {
  std::string date;
  std::string pair;
  std::uint64_t order_id{};
  std::size_t order_index{};
  std::size_t fill_index{};
  std::uint64_t sequence{};
  bool is_exit{};
  bool is_entry_fill{};
  bool is_cash_flow{};
  double cash_flow_amount{};
};

struct CashFlow {
  std::string pair;
  std::uint64_t order_id{};
  std::size_t order_index{};
  std::string date;
  double amount{};
};

double optional_number(const Value &value, std::string_view field,
                       double fallback = 0.0) {
  return number(member(value, field), field, fallback);
}

std::string optional_date(const Value &value, std::string_view field);
std::int64_t timestamp_micros(std::string_view value);

double positive_number(const Value &value, std::string_view field) {
  const auto result = required_number(value, field);
  if (result <= 0.0) {
    throw std::invalid_argument(
        "Persisted evaluation number must be positive: " + std::string(field));
  }
  return result;
}

double nonnegative_number(const Value &value, std::string_view field) {
  const auto result = optional_number(value, field);
  if (result < 0.0) {
    throw std::invalid_argument(
        "Persisted evaluation number must be non-negative: " +
        std::string(field));
  }
  return result;
}

void validate_optional_number(const Value &value, std::string_view field) {
  const auto *found = member(value, field);
  if (found != nullptr && !found->is_null()) {
    (void)number(found, field, 0.0);
  }
}

void validate_optional_text(const Value &value, std::string_view field) {
  const auto *found = member(value, field);
  if (found != nullptr && !found->is_null() && !found->is_string()) {
    throw std::invalid_argument("Persisted evaluation text is invalid: " +
                                std::string(field));
  }
}

void validate_costs(const Value &value) {
  const auto *costs = member(value, "trade_costs");
  if (costs == nullptr || costs->is_null()) {
    return;
  }
  if (!costs->is_object()) {
    throw std::invalid_argument("Persisted trade costs must be an object.");
  }
  (void)sum_costs(costs);
}

void validate_extreme(const Value &value, std::string_view field) {
  const auto *extreme = member(value, field);
  if (extreme == nullptr || extreme->is_null()) {
    return;
  }
  if (!extreme->is_object()) {
    throw std::invalid_argument("Persisted order extreme must be an object: " +
                                std::string(field));
  }
  (void)required_number(*extreme, "price");
  validate_optional_text(*extreme, "date");
  validate_optional_text(*extreme, "source");
  validate_optional_number(*extreme, "distance");
}

void validate_order_fills(const Value &value, bool exits) {
  const auto *fills_value = member(value, exits ? "exit_fills" : "entry_fills");
  if (fills_value == nullptr || fills_value->is_null()) {
    return;
  }
  const auto &fills = array(fills_value, exits ? "exit_fills" : "entry_fills");
  for (const auto &fill : fills) {
    if (!fill.is_object()) {
      throw std::invalid_argument("Persisted order fill must be an object.");
    }
    for (const auto field : {"quantity", "price", "requested_quantity",
                             "remaining_quantity", "fill_ratio"}) {
      validate_optional_number(fill, field);
    }
    for (const auto field : {"date", "source", "status"}) {
      validate_optional_text(fill, field);
    }
    if (exits) {
      for (const auto field :
           {"profit_loss", "capital_after", "gross_profit_loss"}) {
        validate_optional_number(fill, field);
      }
      validate_optional_text(fill, "reason");
    }
    const auto date = optional_date(fill, "date");
    if (!date.empty()) {
      (void)timestamp_micros(date);
    }
    validate_costs(fill);
  }
}

std::string optional_date(const Value &value, std::string_view field) {
  const auto *found = member(value, field);
  if (found == nullptr || found->is_null()) {
    return {};
  }
  const auto date = text(found, field);
  if (date.size() < 19) {
    throw std::invalid_argument("Persisted evaluation timestamp is invalid: " +
                                std::string(field));
  }
  return date;
}

void scale_costs(Value &value, double factor,
                 const std::set<std::string> &per_order_costs) {
  if (!value.is_object()) {
    return;
  }
  auto &costs = object(value);
  for (auto &[component, amount] : costs) {
    if (!per_order_costs.contains(component)) {
      amount = numeric(number(&amount, component, 0.0) * factor);
    }
  }
}

void scale_fills(Value &fills, double factor,
                 const std::set<std::string> &per_order_costs, bool exits) {
  if (!fills.is_array()) {
    throw std::invalid_argument("Persisted order fills must be arrays.");
  }
  for (auto &fill : array(fills)) {
    if (!fill.is_object()) {
      throw std::invalid_argument("Persisted order fill must be an object.");
    }
    for (const auto field :
         {"quantity", "requested_quantity", "remaining_quantity"}) {
      const auto *existing = member(fill, field);
      if (existing != nullptr && !existing->is_null()) {
        set(fill, field, numeric(number(existing, field, 0.0) * factor));
      }
    }
    const auto *costs = member(fill, "trade_costs");
    if (costs != nullptr && !costs->is_null()) {
      auto mutable_costs = *costs;
      scale_costs(mutable_costs, factor, per_order_costs);
      set(fill, "trade_costs", std::move(mutable_costs));
    }
    if (exits) {
      const auto *gross = member(fill, "gross_profit_loss");
      const auto *profit_loss = member(fill, "profit_loss");
      if (gross != nullptr && !gross->is_null()) {
        const auto scaled_gross =
            number(gross, "gross_profit_loss", 0.0) * factor;
        const auto scaled_net =
            scaled_gross - sum_costs(member(fill, "trade_costs"));
        set(fill, "gross_profit_loss", numeric(scaled_gross));
        if (profit_loss != nullptr && !profit_loss->is_null()) {
          set(fill, "profit_loss", numeric(scaled_net));
        }
      } else if (profit_loss != nullptr && !profit_loss->is_null()) {
        set(fill, "profit_loss",
            numeric(number(profit_loss, "profit_loss", 0.0) * factor));
      }
    }
  }
}

void normalize_order(Order &order) {
  auto &value = order.value;
  const auto requested_size = order.requested_size;
  const auto size = optional_number(value, "position_size");
  const auto closed_size = optional_number(value, "closed_position_size");
  const auto requested_margin = order.requested_margin;
  set(value, "pair", Value(order.pair));
  set(value, "portfolio_allocated_initial_margin",
      numeric(requested_margin *
              number(member(value, "portfolio_allocation_factor"),
                     "portfolio_allocation_factor", 1.0)));
  set(value, "entry_requested_quantity", numeric(requested_size));
  set(value, "entry_filled_quantity", numeric(size));
  set(value, "entry_remaining_quantity",
      numeric(optional_number(value, "remaining_entry_quantity")));
  set(value, "entry_fill_ratio",
      numeric(requested_size > 0.0 ? std::min(1.0, size / requested_size)
                                   : 0.0));
  set(value, "exit_filled_quantity", numeric(closed_size));
  set(value, "exit_remaining_quantity",
      numeric(optional_number(value, "remaining_position_size")));
  set(value, "exit_fill_ratio",
      numeric(size > 0.0 ? std::min(1.0, closed_size / size) : 0.0));
  const auto *entry_fills = member(value, "entry_fills");
  if (entry_fills == nullptr) {
    set(value, "entry_fills", Value(Array{}));
  }
  const auto *exit_fills = member(value, "exit_fills");
  if (exit_fills == nullptr) {
    set(value, "exit_fills", Value(Array{}));
  }
}

void allocate_order(Order &order, double factor, double demand,
                    double allocated_risk, double capital,
                    const std::set<std::string> &per_order_costs) {
  auto &value = order.value;
  const auto costs = member(value, "trade_costs") == nullptr
                         ? Value(Object{})
                         : *member(value, "trade_costs");
  Value scaled_costs = costs;
  scale_costs(scaled_costs, factor, per_order_costs);
  const auto gross =
      optional_number(value, "gross_realized_profit_loss",
                      optional_number(value, "realized_profit_loss") +
                          sum_costs(member(value, "trade_costs"))) *
      factor;
  const auto net = gross - sum_costs(&scaled_costs);
  for (const auto field :
       {"position_size", "risk_amount", "remaining_entry_quantity",
        "remaining_position_size", "closed_position_size",
        "cancelled_entry_quantity", "cancelled_exit_quantity"}) {
    set(value, field, numeric(optional_number(value, field) * factor));
  }
  set(value, "gross_realized_profit_loss", numeric(gross));
  set(value, "realized_profit_loss", numeric(net));
  set(value, "trade_costs", std::move(scaled_costs));
  if (member(value, "profit_loss") != nullptr &&
      !member(value, "profit_loss")->is_null()) {
    set(value, "profit_loss", numeric(net));
  }
  auto entry_fills = *member(value, "entry_fills");
  auto exit_fills = *member(value, "exit_fills");
  scale_fills(entry_fills, factor, per_order_costs, false);
  scale_fills(exit_fills, factor, per_order_costs, true);
  set(value, "entry_fills", std::move(entry_fills));
  set(value, "exit_fills", std::move(exit_fills));
  set(value, "portfolio_allocation_factor", numeric(factor));
  set(value, "portfolio_requested_risk_amount", numeric(demand));
  set(value, "portfolio_allocated_risk_amount", numeric(allocated_risk));
  set(value, "capital_at_open", numeric(capital));
}

void reject_order(Order &order, std::string_view reason) {
  auto &value = order.value;
  for (const auto field :
       {"position_size", "risk_amount", "remaining_entry_quantity",
        "remaining_position_size", "closed_position_size",
        "realized_profit_loss", "gross_realized_profit_loss"}) {
    set(value, field, numeric(0.0));
  }
  set(value, "trade_costs", Value(Object{}));
  set(value, "entry_fills", Value(Array{}));
  set(value, "exit_fills", Value(Array{}));
  set(value, "portfolio_entry_rejected", Value(true));
  set(value, "entry_status", Value("cancelled"));
  set(value, "close_date", Value(nullptr));
  set(value, "close_reason", Value(std::string(reason)));
  set(value, "portfolio_rejection_reason", Value(std::string(reason)));
  set(value, "close_price", Value(nullptr));
  set(value, "profit_loss", Value(nullptr));
  order.rejected = true;
}

void build_cash_flows(const Array &pair_runs, std::vector<Order> &orders,
                      std::map<std::string, std::size_t> &order_indices,
                      std::vector<CashFlow> &cash_flows) {
  for (const auto &pair_run : pair_runs) {
    const auto pair_run_id = identifier(pair_run, "id");
    const auto pair = text(member(pair_run, "pair_name"), "pair_name");
    const auto *result = member(pair_run, "result");
    const auto *flows = member(*result, "cash_flows");
    if (flows == nullptr || flows->is_null()) {
      continue;
    }
    for (const auto &flow : array(flows, "cash_flows")) {
      const auto *order_id_value = member(flow, "order_id");
      const auto date = text(member(flow, "recognized_at"), "recognized_at");
      const auto amount = required_number(flow, "amount");
      if (order_id_value == nullptr || date.empty()) {
        throw std::invalid_argument(
            "Cash flow results must reference a valid pair order and date.");
      }
      const auto id = identifier(flow, "order_id");
      const auto key = order_key(pair_run_id, id);
      const auto found = order_indices.find(key);
      if (found == order_indices.end()) {
        throw std::invalid_argument(
            "Cash flow results must reference a valid pair order and date.");
      }
      cash_flows.push_back({pair, id, found->second, date, amount});
    }
  }
  (void)orders;
}

void append_events(const std::vector<Order> &orders,
                   const std::vector<CashFlow> &cash_flows,
                   std::vector<Event> &events) {
  std::uint64_t sequence = 0;
  for (std::size_t order_index = 0; order_index < orders.size();
       ++order_index) {
    const auto &order = orders[order_index];
    if (order.rejected) {
      continue;
    }
    events.push_back({order.open_date, order.pair, order.id, order_index, 0,
                      sequence++, false, false, false, 0.0});
    const auto &value = order.value;
    const auto &entries = array(member(value, "entry_fills"), "entry_fills");
    for (std::size_t index = 0; index < entries.size(); ++index) {
      const auto date = optional_date(entries[index], "date");
      if (!date.empty()) {
        events.push_back({date, order.pair, order.id, order_index, index,
                          sequence++, false, true, false, 0.0});
      }
    }
    const auto &exits = array(member(value, "exit_fills"), "exit_fills");
    for (std::size_t index = 0; index < exits.size(); ++index) {
      const auto date = optional_date(exits[index], "date");
      const auto *profit_loss = member(exits[index], "profit_loss");
      if (!date.empty() && profit_loss != nullptr && !profit_loss->is_null()) {
        events.push_back({date, order.pair, order.id, order_index, index,
                          sequence++, true, false, false, 0.0});
      }
    }
    if (exits.empty() && !order.close_date.empty() &&
        member(value, "profit_loss") != nullptr &&
        !member(value, "profit_loss")->is_null()) {
      events.push_back({order.close_date, order.pair, order.id, order_index, 0,
                        sequence++, true, false, false, 0.0});
    }
  }
  for (const auto &flow : cash_flows) {
    events.push_back({flow.date, flow.pair, flow.order_id, flow.order_index, 0,
                      sequence++, true, false, true, flow.amount});
  }
}

void set_fill_capital(Order &order, std::size_t fill_index, double capital,
                      bool is_last_fill) {
  auto fills_value = *member(order.value, "exit_fills");
  auto &fills = array(fills_value);
  if (fill_index >= fills.size()) {
    throw std::invalid_argument("Persisted exit fill index is invalid.");
  }
  set(fills[fill_index], "capital_after", numeric(capital));
  set(order.value, "exit_fills", std::move(fills_value));
  if (is_last_fill) {
    set(order.value, "capital_after_close", numeric(capital));
  }
}

void set_order_capital(Order &order, double capital) {
  set(order.value, "capital_after_close", numeric(capital));
}

double apply_separate_capital(std::vector<Order> &orders,
                              std::vector<Event> events,
                              double initial_capital) {
  std::stable_sort(
      events.begin(), events.end(), [](const auto &left, const auto &right) {
        return std::tie(left.date, left.pair, left.order_id, left.sequence) <
               std::tie(right.date, right.pair, right.order_id, right.sequence);
      });
  auto capital = initial_capital;
  for (const auto &event : events) {
    auto &order = orders[event.order_index];
    if (event.is_cash_flow) {
      if (!order.rejected) {
        capital += event.cash_flow_amount;
      }
      continue;
    }
    if (!event.is_exit) {
      if (!event.is_entry_fill) {
        continue;
      }
      const auto &fill = array(member(order.value, "entry_fills"),
                               "entry_fills")[event.fill_index];
      capital -= sum_costs(member(fill, "trade_costs"));
      continue;
    }
    if (event.fill_index <
        array(member(order.value, "exit_fills"), "exit_fills").size()) {
      const auto &fills =
          array(member(order.value, "exit_fills"), "exit_fills");
      const auto &fill = fills[event.fill_index];
      capital += optional_number(fill, "profit_loss");
      const bool last =
          !order.close_date.empty() && event.fill_index + 1 == fills.size();
      set_fill_capital(order, event.fill_index, capital, last);
    } else {
      capital += optional_number(order.value, "profit_loss");
      set_order_capital(order, capital);
    }
  }
  if (!std::isfinite(capital)) {
    throw std::overflow_error("Separate portfolio capital overflowed.");
  }
  return capital;
}

double apply_shared_capital(std::vector<Order> &orders,
                            std::vector<Event> events, double initial_capital,
                            const Value &configuration) {
  if (!std::isfinite(initial_capital) || initial_capital <= 0.0) {
    throw std::invalid_argument(
        "Shared portfolio capital must be a positive finite number.");
  }
  std::stable_sort(
      events.begin(), events.end(), [](const auto &left, const auto &right) {
        if (left.date != right.date) {
          return left.date < right.date;
        }
        if (left.is_exit != right.is_exit) {
          return left.is_exit > right.is_exit;
        }
        if (left.is_entry_fill != right.is_entry_fill) {
          return left.is_entry_fill < right.is_entry_fill;
        }
        return std::tie(left.pair, left.order_id, left.sequence) <
               std::tie(right.pair, right.order_id, right.sequence);
      });
  const auto per_order_costs = per_order_cost_components(&configuration);
  const auto unfilled_policy =
      text(member(configuration, "unfilled_order_policy"),
           "unfilled_order_policy", "keep");
  double capital = initial_capital;
  double reserved_risk = 0.0;
  double reserved_margin = 0.0;
  std::vector<double> demands(orders.size(), 0.0);
  std::vector<double> sizing_factors(orders.size(), 1.0);
  std::vector<double> margin_demands(orders.size(), 0.0);
  std::size_t offset = 0;
  while (offset < events.size()) {
    const auto date = events[offset].date;
    auto end = offset;
    while (end < events.size() && events[end].date == date) {
      ++end;
    }

    for (auto event_index = offset; event_index < end; ++event_index) {
      const auto &event = events[event_index];
      if (!event.is_exit) {
        continue;
      }
      auto &order = orders[event.order_index];
      if (order.rejected) {
        continue;
      }
      if (event.is_cash_flow) {
        const auto factor =
            optional_number(order.value, "portfolio_allocation_factor", 1.0);
        capital += event.cash_flow_amount * factor;
        continue;
      }

      const auto old_active_risk = order.active_risk;
      const auto old_active_margin = order.active_margin;
      double release_risk = old_active_risk;
      double release_margin = old_active_margin;
      if (event.fill_index <
          array(member(order.value, "exit_fills"), "exit_fills").size()) {
        const auto &fills =
            array(member(order.value, "exit_fills"), "exit_fills");
        const auto &fill = fills[event.fill_index];
        capital += optional_number(fill, "profit_loss");
        const auto risk_per_unit = order.requested_risk / order.requested_size;
        const auto margin_per_unit =
            order.requested_margin / order.requested_size;
        const auto quantity = optional_number(fill, "quantity");
        release_risk = std::min(old_active_risk, risk_per_unit * quantity);
        release_margin =
            std::min(old_active_margin, margin_per_unit * quantity);
        const bool last =
            !order.close_date.empty() && event.fill_index + 1 == fills.size();
        if (last) {
          release_risk = old_active_risk;
          release_margin = old_active_margin;
        }
        set_fill_capital(order, event.fill_index, capital, last);
      } else {
        capital += optional_number(order.value, "profit_loss");
        set_order_capital(order, capital);
      }
      order.active_risk = std::max(0.0, old_active_risk - release_risk);
      order.active_margin = std::max(0.0, old_active_margin - release_margin);
      reserved_risk = std::max(0.0, reserved_risk - release_risk);
      reserved_margin = std::max(0.0, reserved_margin - release_margin);
    }

    std::vector<const Event *> entry_events;
    for (auto event_index = offset; event_index < end; ++event_index) {
      const auto &event = events[event_index];
      if (!event.is_exit && !event.is_entry_fill) {
        entry_events.push_back(&event);
      }
    }
    double total_demand = 0.0;
    double total_margin_demand = 0.0;
    for (const auto *event : entry_events) {
      auto &order = orders[event->order_index];
      const auto cancelled_entry =
          optional_number(order.value, "cancelled_entry_quantity");
      const auto risk_basis =
          unfilled_policy == "cancel" && cancelled_entry > 0.0
              ? optional_number(order.value, "risk_amount")
              : order.requested_risk;
      const auto local_capital = order.initial_local_capital;
      if (local_capital <= 0.0) {
        throw std::invalid_argument("A portfolio-managed order must have "
                                    "positive local capital at entry.");
      }
      const auto sizing_factor = capital / local_capital;
      const auto demand = risk_basis * sizing_factor;
      demands[event->order_index] = demand;
      sizing_factors[event->order_index] = sizing_factor;
      const auto margin_basis_factor =
          unfilled_policy == "cancel" && cancelled_entry > 0.0
              ? std::min(1.0, optional_number(order.value, "position_size") /
                                  order.requested_size)
              : 1.0;
      margin_demands[event->order_index] =
          order.requested_margin * sizing_factor * margin_basis_factor;
      total_demand += demand;
      total_margin_demand += margin_demands[event->order_index];
    }
    const auto available_capital = std::max(0.0, capital - reserved_risk);
    double fixed_costs = 0.0;
    double variable_costs = 0.0;
    for (const auto *event : entry_events) {
      const auto &order = orders[event->order_index];
      const auto &fills =
          array(member(order.value, "entry_fills"), "entry_fills");
      for (const auto &fill : fills) {
        const auto *costs = member(fill, "trade_costs");
        if (costs == nullptr || !costs->is_object()) {
          continue;
        }
        for (const auto &[component, amount_value] : costs->get<Object>()) {
          const auto amount = number(&amount_value, component, 0.0);
          if (per_order_costs.contains(component)) {
            fixed_costs += amount;
          } else {
            variable_costs += amount * sizing_factors[event->order_index];
          }
        }
      }
    }
    const auto available_after_fixed =
        std::max(0.0, available_capital - fixed_costs);
    const auto allocation_demand = total_demand + variable_costs;
    const auto risk_factor =
        allocation_demand > available_after_fixed && allocation_demand > 0.0
            ? available_after_fixed / allocation_demand
            : 1.0;
    const auto available_margin =
        std::max(0.0, capital - reserved_margin - fixed_costs);
    const auto margin_allocation_demand = total_margin_demand + variable_costs;
    const auto margin_factor = margin_allocation_demand > available_margin &&
                                       margin_allocation_demand > 0.0
                                   ? available_margin / margin_allocation_demand
                                   : 1.0;
    const auto shared_factor = std::min(risk_factor, margin_factor);
    for (const auto *event : entry_events) {
      auto &order = orders[event->order_index];
      const auto demand = demands[event->order_index];
      const auto factor = sizing_factors[event->order_index] * shared_factor;
      const auto allocated_risk = demand * shared_factor;
      if (factor == 0.0 && order.requested_risk > 0.0) {
        const auto reason = margin_factor == 0.0
                                ? "insufficient_shared_initial_margin"
                                : "portfolio_capital_unavailable";
        allocate_order(order, factor, demand, allocated_risk, capital,
                       per_order_costs);
        reject_order(order, reason);
        set(order.value, "portfolio_allocation_factor", numeric(factor));
        set(order.value, "portfolio_requested_risk_amount", numeric(demand));
        set(order.value, "portfolio_allocated_risk_amount",
            numeric(allocated_risk));
        continue;
      }
      allocate_order(order, factor, demand, allocated_risk, capital,
                     per_order_costs);
      order.active_risk = allocated_risk;
      order.active_margin = margin_demands[event->order_index] * shared_factor;
      reserved_risk += order.active_risk;
      reserved_margin += order.active_margin;
    }

    for (auto event_index = offset; event_index < end; ++event_index) {
      const auto &event = events[event_index];
      if (event.is_exit || !event.is_entry_fill) {
        continue;
      }
      const auto &order = orders[event.order_index];
      if (order.rejected) {
        continue;
      }
      const auto &fill = array(member(order.value, "entry_fills"),
                               "entry_fills")[event.fill_index];
      capital -= sum_costs(member(fill, "trade_costs"));
    }
    offset = end;
  }
  if (!std::isfinite(capital)) {
    throw std::overflow_error("Shared portfolio capital overflowed.");
  }
  return capital;
}

Value execution_config(const Value &configuration) {
  Object result;
  const auto copy = [&configuration, &result](std::string_view source,
                                              std::string_view target,
                                              Value fallback) {
    const auto *value = member(configuration, source);
    result[std::string(target)] =
        value == nullptr ? std::move(fallback) : *value;
  };
  const auto copy_number = [&configuration, &result](std::string_view source,
                                                     std::string_view target,
                                                     double fallback) {
    result[std::string(target)] =
      numeric(configuration_number(member(configuration, source), source,
                     fallback));
  };
  result["slippage_enabled"] =
      Value(filter_boolean(member(configuration, "slippage_enabled")));
  copy("slippage_mode", "slippage_mode", Value("fixed"));
  copy("slippage_direction", "slippage_direction", Value("adverse_only"));
  copy("slippage_unit", "slippage_unit", Value("pips"));
  copy_number(
      "fixed_slippage", "fixed_slippage",
      configuration_number(member(configuration, "slippage_pips"),
                 "slippage_pips", 0.0));
  copy_number("slippage_pips", "slippage_pips", 0.0);
  const auto *pip_size = member(configuration, "slippage_pip_size");
  result["slippage_pip_size"] =
      pip_size == nullptr || pip_size->is_null()
          ? Value(nullptr)
        : numeric(configuration_number(pip_size, "slippage_pip_size", 0.0));
  copy_number("base_slippage", "base_slippage", 0.0);
  copy_number("volatility_factor", "volatility_factor", 0.0);
  copy_number("volume_impact_factor", "volume_impact_factor", 0.0);
  copy_number("spread_factor", "spread_factor", 0.0);
  copy_number("maximum_slippage", "maximum_slippage", 10.0);
  copy_number("minimum_slippage", "minimum_slippage", 0.0);
  copy("distribution", "distribution", Value("uniform"));
  copy_number("mean", "mean", 0.0);
  copy_number("standard_deviation", "standard_deviation", 1.0);
  const auto *random_seed = member(configuration, "random_seed");
  result["random_seed"] =
      random_seed == nullptr || random_seed->is_null()
          ? Value(nullptr)
          : Value(static_cast<int>(configuration_number(
            random_seed, "random_seed", 0.0)));
  result["partial_fill_enabled"] =
      Value(filter_boolean(member(configuration, "partial_fill_enabled")));
  copy("partial_fill_mode", "partial_fill_mode", Value("fixed"));
  copy_number("partial_fill_ratio", "partial_fill_ratio", 1.0);
  copy_number("max_participation_rate", "max_participation_rate", 0.1);
  copy("volume_source", "volume_source", Value("traded_volume"));
  copy("execution_volume_period", "execution_volume_period", Value("candle"));
  copy("unfilled_order_policy", "unfilled_order_policy", Value("keep"));
  result["include_cash_flows"] =
      Value(filter_boolean(member(configuration, "include_cash_flows")));
  const auto *trade_costs = member(configuration, "trade_costs");
  result["trade_costs"] =
      trade_costs == nullptr ? Value(Object{}) : *trade_costs;
  return Value(std::move(result));
}

Value build_result(Array &pair_runs, const Value &configuration,
                   std::string_view market_type_name,
                   std::vector<Order> &orders, double initial_capital,
                   double ending_capital, const std::vector<CashFlow> &flows,
                   bool include_decisions) {
  Array decisions;
  for (auto &pair_run : pair_runs) {
    const auto pair = text(member(pair_run, "pair_name"), "pair_name");
    auto &result = *member(pair_run, "result");
    if (!include_decisions) {
      if (auto *pair_decisions = member(result, "results");
          pair_decisions != nullptr && pair_decisions->is_array()) {
        Array{}.swap(std::get<Array>(*pair_decisions));
      }
      continue;
    }
    auto &pair_decisions = array(member(result, "results"), "results");
    for (auto &decision : pair_decisions) {
      set(decision, "pair", Value(pair));
      decisions.push_back(std::move(decision));
    }
    Array{}.swap(pair_decisions);
  }
  std::stable_sort(
      decisions.begin(), decisions.end(),
      [](const auto &left, const auto &right) {
        const auto *left_candle = member(left, "candle");
        const auto *right_candle = member(right, "candle");
        if (left_candle == nullptr || right_candle == nullptr) {
          throw std::invalid_argument(
              "Persisted decisions require candle timestamps.");
        }
        const auto left_date =
            text(member(*left_candle, "price_date"), "price_date");
        const auto right_date =
            text(member(*right_candle, "price_date"), "price_date");
        return std::make_tuple(left_date, text(member(left, "pair"), "pair")) <
               std::make_tuple(right_date, text(member(right, "pair"), "pair"));
      });
  Array order_history;
  for (auto &order : orders) {
    normalize_order(order);
    order_history.push_back(order.value);
  }
  const auto order_less = [](const auto &left, const auto &right) {
    const auto left_close =
        text(member(left, "close_date"), "close_date", "9999-12-31 23:59:59");
    const auto right_close =
        text(member(right, "close_date"), "close_date", "9999-12-31 23:59:59");
    const auto left_pair = text(member(left, "pair"), "pair");
    const auto right_pair = text(member(right, "pair"), "pair");
    const auto left_id = identifier(left, "id");
    const auto right_id = identifier(right, "id");
    return std::tie(left_close, left_pair, left_id) <
           std::tie(right_close, right_pair, right_id);
  };
  std::stable_sort(order_history.begin(), order_history.end(), order_less);

  Array cash_flows;
  double cash_flow_total = 0.0;
  for (const auto &flow : flows) {
    const auto &order = orders.at(flow.order_index).value;
    if (flag(member(order, "portfolio_entry_rejected"),
             "portfolio_entry_rejected")) {
      continue;
    }
    const auto factor = number(member(order, "portfolio_allocation_factor"),
                               "portfolio_allocation_factor", 1.0);
    const auto amount = flow.amount * factor;
    cash_flows.emplace_back(Object{{"pair", Value(flow.pair)},
                                   {"order_id", integer(flow.order_id)},
                                   {"recognized_at", Value(flow.date)},
                                   {"amount", numeric(amount)}});
    cash_flow_total += amount;
  }

  double initial_sum = 0.0;
  double ending_sum = 0.0;
  for (const auto &pair_run : pair_runs) {
    const auto &pair_result = *member(pair_run, "result");
    const auto default_initial = configuration_number(
        member(configuration, "initial_capital"), "initial_capital", 0.0);
    const auto pair_initial = number(member(pair_result, "initial_capital"),
                                     "initial_capital", default_initial);
    initial_sum += pair_initial;
    ending_sum +=
        number(member(pair_result, "ending_capital"), "ending_capital",
               number(member(pair_result, "initial_capital"), "initial_capital",
                      default_initial));
  }
  const auto count = static_cast<double>(pair_runs.size());
  Object result{
      {"pair", Value("Overall · " + std::string(market_type_name))},
      {"timeframe",
       Value(text(member(configuration, "timeframe_name"), "timeframe_name"))},
      {"from", Value(text(member(configuration, "from"), "from"))},
      {"to", Value(text(member(configuration, "to"), "to"))},
      {"initial_capital", numeric(initial_capital)},
      {"capital_mode", Value(text(member(configuration, "capital_mode"),
                                  "capital_mode", "separate"))},
      {"successful_pair_count", integer(pair_runs.size())},
      {"average_initial_capital_per_pair", numeric(initial_sum / count)},
      {"average_ending_capital_per_pair", numeric(ending_sum / count)},
      {"execution_config", execution_config(configuration)},
      {"ending_capital", numeric(ending_capital)},
      {"cash_flows", Value(std::move(cash_flows))},
      {"cash_flow_total", numeric(cash_flow_total)},
      {"results", Value(std::move(decisions))},
      {"order_history", Value(std::move(order_history))}};
  return Value(std::move(result));
}

std::int64_t timestamp_micros(std::string_view value) {
  if (value.size() < 19 || value[4] != '-' || value[7] != '-' ||
      (value[10] != ' ' && value[10] != 'T') || value[13] != ':' ||
      value[16] != ':') {
    throw std::invalid_argument("Persisted evaluation timestamp is invalid.");
  }
  const auto part = [value](std::size_t offset, std::size_t size) {
    int number_value{};
    const auto parsed = std::from_chars(
        value.data() + offset, value.data() + offset + size, number_value);
    if (parsed.ec != std::errc{} ||
        parsed.ptr != value.data() + offset + size) {
      throw std::invalid_argument("Persisted evaluation timestamp is invalid.");
    }
    return number_value;
  };
  const std::chrono::year_month_day date{
      std::chrono::year{part(0, 4)},
      std::chrono::month{static_cast<unsigned>(part(5, 2))},
      std::chrono::day{static_cast<unsigned>(part(8, 2))}};
  const auto hours = part(11, 2);
  const auto minutes = part(14, 2);
  const auto seconds = part(17, 2);
  if (!date.ok() || hours > 23 || minutes > 59 || seconds > 59) {
    throw std::invalid_argument("Persisted evaluation timestamp is invalid.");
  }
  std::int64_t micros = 0;
  if (value.size() > 19 && value[19] == '.') {
    std::size_t digits = 0;
    for (std::size_t index = 20; index < value.size() && value[index] >= '0' &&
                                 value[index] <= '9' && digits < 6;
         ++index, ++digits) {
      micros = micros * 10 + value[index] - '0';
    }
    while (digits++ < 6) {
      micros *= 10;
    }
  }
  const auto time = std::chrono::sys_days{date}.time_since_epoch() +
                    std::chrono::hours{hours} + std::chrono::minutes{minutes} +
                    std::chrono::seconds{seconds};
  return std::chrono::duration_cast<std::chrono::microseconds>(time).count() +
         micros;
}

NkbEvaluationMetricsOutput calculate_metrics(const Value &result,
                                             double initial_capital) {
  const auto &orders = array(member(result, "order_history"), "order_history");
  std::vector<NkbEvaluationMetricsTrade> trades;
  std::vector<NkbEvaluationMetricsMovement> movements;
  trades.reserve(orders.size());
  for (std::size_t order_index = 0; order_index < orders.size();
       ++order_index) {
    const auto &order = orders[order_index];
    const auto *profit_loss = member(order, "profit_loss");
    const bool has_profit_loss =
        profit_loss != nullptr && !profit_loss->is_null();
    const bool rejected = flag(member(order, "portfolio_entry_rejected"),
                               "portfolio_entry_rejected");
    const auto close_date = optional_date(order, "close_date");
    trades.push_back({
        .profit_loss =
            has_profit_loss ? number(profit_loss, "profit_loss", 0.0) : 0.0,
        .has_profit_loss = has_profit_loss ? 1 : 0,
        .is_closed = close_date.empty() ? 0 : 1,
        .portfolio_entry_rejected = rejected ? 1 : 0,
    });
    const auto &exit_fills = array(member(order, "exit_fills"), "exit_fills");
    if (!exit_fills.empty()) {
      for (std::size_t fill_index = 0; fill_index < exit_fills.size();
           ++fill_index) {
        const auto date = optional_date(exit_fills[fill_index], "date");
        const auto *capital_after =
            member(exit_fills[fill_index], "capital_after");
        if (date.empty() || capital_after == nullptr ||
            capital_after->is_null()) {
          continue;
        }
        movements.push_back({
            .timestamp_micros = timestamp_micros(date),
            .order_index = order_index,
            .fill_index = fill_index,
            .capital_after = number(capital_after, "capital_after", 0.0),
            .portfolio_entry_rejected = rejected ? 1 : 0,
        });
      }
    } else {
      const auto *capital_after = member(order, "capital_after_close");
      if (!close_date.empty() && capital_after != nullptr &&
          !capital_after->is_null()) {
        movements.push_back({
            .timestamp_micros = timestamp_micros(close_date),
            .order_index = order_index,
            .fill_index = 0,
            .capital_after = number(capital_after, "capital_after_close", 0.0),
            .portfolio_entry_rejected = rejected ? 1 : 0,
        });
      }
    }
  }
  NkbEvaluationMetricsInput input{
      .trades = trades.data(),
      .trade_count = trades.size(),
      .movements = movements.data(),
      .movement_count = movements.size(),
      .initial_capital = initial_capital,
  };
  NkbEvaluationMetricsOutput output{};
  const auto status = calculate_performance_metrics(input, output);
  if (status != NKB_STATUS_OK) {
    throw std::invalid_argument("Native overall performance metrics failed.");
  }
  return output;
}

Value metrics_json(const NkbEvaluationMetricsOutput &metrics) {
  return Value(Object{
      {"hasProfitFactor", Value(metrics.has_profit_factor != 0)},
      {"profitFactor",
       metrics.has_profit_factor != 0 && std::isfinite(metrics.profit_factor)
           ? numeric(metrics.profit_factor)
           : Value(nullptr)},
      {"closedTradeCount", integer(metrics.closed_trade_count)},
      {"averageDrawdownPercent", numeric(metrics.average_drawdown_percent)},
      {"maximumDrawdownPercent", numeric(metrics.maximum_drawdown_percent)},
      {"medianDrawdownPercent", numeric(metrics.median_drawdown_percent)}});
}

} // namespace

iguana::jvalue combine_persisted_overall_evaluation_value(
    std::string persisted_results_json, std::string_view configuration_json,
    std::string_view market_type_name, bool include_decisions,
    bool include_performance_metrics) {
  Value envelope;
  Value configuration;
  envelope = nikaido::json::parse_persisted_json(persisted_results_json);
  std::string{}.swap(persisted_results_json);
  iguana::parse(configuration, configuration_json);
  if (!envelope.is_object() || !configuration.is_object() ||
      market_type_name.empty()) {
    throw std::invalid_argument(
        "Overall evaluation requires valid run metadata and pair results.");
  }
  auto *pair_runs_value = member(envelope, "pair_runs");
  auto &pair_runs = array(*pair_runs_value);
  if (text(member(configuration, "decision_mode"), "decision_mode") ==
          "portfolio_target" ||
      member(configuration, "max_gross_leverage") != nullptr) {
    throw std::invalid_argument(
        "Portfolio target mode is no longer supported.");
  }
  if (pair_runs.empty()) {
    throw std::invalid_argument(
        "At least one successful pair result is required for aggregation.");
  }
  const auto capital_mode =
      text(member(configuration, "capital_mode"), "capital_mode", "separate");
  if (capital_mode != "shared" && capital_mode != "separate") {
    throw std::invalid_argument(
        "The market-type run has an unsupported capital mode.");
  }
  const auto configured_initial = configuration_number(
      member(configuration, "initial_capital"), "initial_capital", 0.0);

  std::vector<Order> orders;
  std::map<std::string, std::size_t> order_indices;
  for (auto &pair_run : pair_runs) {
    const auto pair_run_id = identifier(pair_run, "id");
    const auto pair = text(member(pair_run, "pair_name"), "pair_name");
    auto *pair_result = member(pair_run, "result");
    if (pair_result == nullptr || !pair_result->is_object()) {
      throw std::invalid_argument("Persisted pair result must be an object.");
    }
    auto &pair_orders =
        array(member(*pair_result, "order_history"), "order_history");
    for (auto &raw_order : pair_orders) {
      if (!raw_order.is_object()) {
        throw std::invalid_argument("Persisted order must be an object.");
      }
      Order order;
      order.pair = pair;
      order.pair_run_id = pair_run_id;
      order.id = identifier(raw_order, "id");
      order.open_date = optional_date(raw_order, "open_date");
      if (order.open_date.empty() || pair.empty()) {
        throw std::invalid_argument("A portfolio-managed order must have a "
                                    "valid opening date and pair.");
      }
      (void)timestamp_micros(order.open_date);
      order.close_date = optional_date(raw_order, "close_date");
      if (!order.close_date.empty()) {
        (void)timestamp_micros(order.close_date);
      }
      order.requested_size =
          positive_number(raw_order, "requested_position_size");
      order.requested_risk =
          positive_number(raw_order, "requested_risk_amount");
      order.requested_margin =
          nonnegative_number(raw_order, "requested_initial_margin");
      order.initial_local_capital =
          positive_number(raw_order, "capital_at_open");
      const auto signal = text(member(raw_order, "signal"), "signal");
      const auto unit =
          text(member(raw_order, "quantity_unit"), "quantity_unit");
      const auto quantity_unit =
          positive_number(raw_order, "quantity_multiplier");
      const auto pnl_multiplier = positive_number(raw_order, "pnl_multiplier");
      const auto strategy_quantity =
          positive_number(raw_order, "strategy_quantity");
      (void)required_number(raw_order, "entry_price");
      (void)required_number(raw_order, "stop_loss");
      (void)required_number(raw_order, "take_profit");
      const auto entry_type =
          text(member(raw_order, "entry_order_type"), "entry_order_type");
      const auto requested_entry_price =
          member(raw_order, "requested_entry_price");
      const auto entry_status =
          text(member(raw_order, "entry_status"), "entry_status", "filled");
      const auto exit_status = text(member(raw_order, "exit_status"),
                                    "exit_status", "not_requested");
      const auto valid_entry_status =
          entry_status == "pending" || entry_status == "partially_filled" ||
          entry_status == "filled" || entry_status == "cancelled";
      const auto valid_exit_status =
          exit_status == "not_requested" || exit_status == "pending" ||
          exit_status == "partially_filled" || exit_status == "filled" ||
          exit_status == "cancelled";
      if ((signal != "long" && signal != "short") ||
          (unit != "units" && unit != "contract" && unit != "lot") ||
          quantity_unit <= 0.0 || pnl_multiplier <= 0.0 ||
          strategy_quantity <= 0.0 ||
          (!entry_type.empty() && entry_type != "market" &&
           entry_type != "limit") ||
          ((entry_type == "limit") != (requested_entry_price != nullptr &&
                                       !requested_entry_price->is_null())) ||
          !valid_entry_status || !valid_exit_status) {
        throw std::invalid_argument("A persisted portfolio order has invalid "
                                    "strategy or execution data.");
      }
      if (requested_entry_price != nullptr &&
          !requested_entry_price->is_null() &&
          positive_number(raw_order, "requested_entry_price") <= 0.0) {
        throw std::invalid_argument(
            "Portfolio requested entry price must be positive.");
      }
      for (const auto field :
           {"risk_amount", "cancelled_entry_quantity", "position_size",
            "remaining_entry_quantity", "remaining_position_size",
            "closed_position_size", "cancelled_exit_quantity"}) {
        (void)nonnegative_number(raw_order, field);
      }
      for (const auto field :
           {"profit_loss", "realized_profit_loss", "gross_realized_profit_loss",
            "capital_after_close"}) {
        validate_optional_number(raw_order, field);
      }
      for (const auto field : {"entry_price_source", "close_reason",
                               "portfolio_rejection_reason", "decision_date"}) {
        validate_optional_text(raw_order, field);
      }
      const auto decision_date = optional_date(raw_order, "decision_date");
      if (!decision_date.empty()) {
        (void)timestamp_micros(decision_date);
      }
      for (const auto field : {"closest_to_stop_loss", "closest_to_take_profit",
                               "adverse_extreme", "favorable_extreme"}) {
        validate_extreme(raw_order, field);
      }
      validate_costs(raw_order);
      validate_order_fills(raw_order, false);
      validate_order_fills(raw_order, true);
      order.rejected = flag(member(raw_order, "portfolio_entry_rejected"),
                            "portfolio_entry_rejected");
      const auto index = orders.size();
      if (!order_indices.emplace(order_key(order.pair_run_id, order.id), index)
           .second) {
        throw std::invalid_argument(
            "Persisted pair results contain duplicate order identifiers.");
      }
      const auto has_entry_fills = member(raw_order, "entry_fills") != nullptr;
      const auto has_exit_fills = member(raw_order, "exit_fills") != nullptr;
      order.value = std::move(raw_order);
      if (!has_entry_fills) {
        set(order.value, "entry_fills", Value(Array{}));
      }
      if (!has_exit_fills) {
        set(order.value, "exit_fills", Value(Array{}));
      }
      orders.push_back(std::move(order));
    }
    Array{}.swap(pair_orders);
  }

  std::vector<CashFlow> cash_flows;
  build_cash_flows(pair_runs, orders, order_indices, cash_flows);
  std::vector<Event> events;
  append_events(orders, cash_flows, events);

  double initial_capital = configured_initial;
  double ending_capital = initial_capital;
  if (capital_mode == "separate") {
    initial_capital = 0.0;
    for (const auto &pair_run : pair_runs) {
      const auto &pair_result = *member(pair_run, "result");
      initial_capital += number(member(pair_result, "initial_capital"),
                                "initial_capital", configured_initial);
    }
    ending_capital =
        apply_separate_capital(orders, std::move(events), initial_capital);
  } else {
    ending_capital = apply_shared_capital(orders, std::move(events),
                                          initial_capital, configuration);
  }
  if (!std::isfinite(ending_capital)) {
    throw std::overflow_error("Overall ending capital overflowed.");
  }

  auto result = build_result(pair_runs, configuration, market_type_name, orders,
                             initial_capital, ending_capital, cash_flows,
                             include_decisions);
  Object response;
  response["result"] = std::move(result);
  response["successful_pair_count"] = integer(pair_runs.size());
  if (include_performance_metrics) {
    const auto metrics =
        calculate_metrics(response.at("result"), initial_capital);
    response["performance_metrics"] = metrics_json(metrics);
  } else {
    response["performance_metrics"] = Value(Object{});
  }
  return Value(std::move(response));
}

std::string
combine_persisted_overall_evaluation(std::string persisted_results_json,
                                     std::string_view configuration_json,
                                     std::string_view market_type_name,
                                     bool include_decisions) {
  auto evaluation = combine_persisted_overall_evaluation_value(
      std::move(persisted_results_json), configuration_json, market_type_name,
      include_decisions);
  std::string json;
  append_json(evaluation, json);
  return json;
}

} // namespace nikaido::evaluation
