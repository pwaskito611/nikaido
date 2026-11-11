#include "SpreadStress.hpp"
#include "shared/json/SimdJsonParser.hpp"

#include <iguana/json_reader.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <charconv>
#include <limits>
#include <map>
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

bool numeric(const Value *value, double &result) {
  if (value == nullptr || !value->is_number()) {
    return false;
  }
  result = value->is_int() ? static_cast<double>(value->get<int>())
                           : value->get<double>();
  return std::isfinite(result);
}

bool text(const Value *value, std::string &result) {
  if (value == nullptr || !value->is_string()) {
    return false;
  }
  result = value->get<std::string>();
  return true;
}

bool boolean(const Value *value, bool fallback = false) {
  if (value == nullptr || value->is_null()) {
    return fallback;
  }
  return value->is_bool() && value->get<bool>();
}

double finite_or(const Value &value, std::string_view key,
                 double fallback) {
  const auto *field = member(value, key);
  if (field == nullptr || field->is_null()) {
    return fallback;
  }
  double result{};
  if (!numeric(field, result)) {
    throw std::invalid_argument("Spread stress order value is invalid: " +
                                std::string(key));
  }
  return result;
}

std::string optional_text(const Value &value, std::string_view key,
                          std::string fallback = {}) {
  const auto *field = member(value, key);
  if (field == nullptr || field->is_null()) {
    return fallback;
  }
  std::string result;
  if (!text(field, result)) {
    throw std::invalid_argument("Spread stress order text is invalid: " +
                                std::string(key));
  }
  return result;
}

std::string quote_from_pair(std::string_view pair) {
  const auto separator = pair.find('/');
  if (separator == std::string_view::npos || separator == 0 ||
      separator + 1 >= pair.size() ||
      pair.find('/', separator + 1) != std::string_view::npos) {
    return {};
  }
  std::string quote(pair.substr(separator + 1));
  std::transform(quote.begin(), quote.end(), quote.begin(),
                 [](unsigned char character) {
                   return static_cast<char>(std::toupper(character));
                 });
  return quote;
}

double pip_size(std::string_view pair) {
  return quote_from_pair(pair) == "JPY" ? 0.01 : 0.0001;
}

struct Event {
  std::string date;
  std::string phase;
  double bid{};
  double ask{};
  bool has_bid{};
  bool has_ask{};
  bool has_spread{};
  double spread{};
};

struct TradeResult {
  std::uint64_t id{};
  std::string pair;
  bool has_entry_spread{};
  bool has_minimum_spread{};
  bool has_maximum_spread{};
  double entry_spread_pips{};
  double minimum_spread_pips{};
  double maximum_spread_pips{};
  double scenario_minimum_spread_pips{};
  double scenario_maximum_spread_pips{};
  double additional_entry_cost{};
  double additional_exit_cost{};
  bool stop_loss_touched{};
  bool stop_loss_triggered_by_spread{};
  bool has_baseline_profit_loss{};
  bool has_scenario_profit_loss{};
  double baseline_profit_loss{};
  double scenario_profit_loss{};
  bool synthetic{};
};

struct Totals {
  std::uint64_t trades_with_observed_spread{};
  double additional_entry_cost{};
  double additional_exit_cost{};
  double baseline_net_profit_loss{};
  double scenario_net_profit_loss{};
  std::uint64_t stop_loss_touched_count{};
  std::uint64_t stop_loss_triggered_by_spread_count{};
  std::vector<TradeResult> trades;
};

std::string phase_from_source(std::string_view source) {
  constexpr std::string_view phases[]{"mid_low", "midpoint", "mid_high",
                                      "open", "low", "high", "close"};
  for (const auto phase : phases) {
    if (source == phase ||
        (source.size() > phase.size() &&
         source.ends_with(std::string("_") + std::string(phase)))) {
      return std::string(phase);
    }
  }
  return {};
}

bool observed_spread_at(const std::vector<Event> &events,
                        std::string_view date, std::string_view phase,
                        double &spread) {
  for (const auto &event : events) {
    if (event.date == date && (phase.empty() || event.phase == phase) &&
        event.has_spread) {
      spread = event.spread;
      return true;
    }
  }
  return false;
}

std::string entry_date(const Value &order) {
  const auto *fills = member(order, "entry_fills");
  if (fills != nullptr && fills->is_array()) {
    const auto &list = std::get<Array>(*fills);
    if (!list.empty()) {
      const auto date = optional_text(list.front(), "date");
      if (!date.empty()) {
        return date;
      }
    }
  }
  return optional_text(order, "open_date");
}

bool entry_spread(const std::vector<Event> &events, const Value &order,
                  std::string_view date, double &spread) {
  const auto *fills_value = member(order, "entry_fills");
  double weighted_spread = 0.0;
  double filled_quantity = 0.0;
  if (fills_value != nullptr && fills_value->is_array()) {
    for (const auto &fill : std::get<Array>(*fills_value)) {
      const auto fill_date = optional_text(fill, "date");
      const auto source = optional_text(fill, "source");
      const auto quantity = finite_or(fill, "quantity", 0.0);
      double observed{};
      if (!fill_date.empty() && quantity > 0.0 &&
          observed_spread_at(events, fill_date, phase_from_source(source),
                             observed)) {
        weighted_spread += observed * quantity;
        filled_quantity += quantity;
      }
    }
  }
  if (filled_quantity > 0.0) {
    spread = weighted_spread / filled_quantity;
    return std::isfinite(spread);
  }
  const auto source = optional_text(order, "entry_price_source");
  return observed_spread_at(events, date, phase_from_source(source), spread);
}

std::pair<std::size_t, std::size_t>
active_event_range(const std::vector<Event> &events, const Value &order,
                   std::string_view open_date, std::string_view close_date,
                   bool is_long, bool &has_range) {
  has_range = false;
  if (events.empty() || open_date.empty()) {
    return {};
  }
  std::string entry_source;
  const auto *entry_fills = member(order, "entry_fills");
  if (entry_fills != nullptr && entry_fills->is_array() &&
      !std::get<Array>(*entry_fills).empty()) {
    entry_source = optional_text(std::get<Array>(*entry_fills).front(),
                                 "source");
  }
  if (entry_source.empty()) {
    entry_source = optional_text(order, "entry_price_source");
  }
  const auto entry_phase = phase_from_source(entry_source);
  std::size_t start_index = events.size();
  for (std::size_t index = 0; index < events.size(); ++index) {
    const auto &event = events[index];
    if (event.date > open_date ||
        (event.date == open_date &&
         (entry_phase.empty() || event.phase == entry_phase))) {
      start_index = index;
      break;
    }
  }
  if (start_index == events.size()) {
    return {};
  }

  std::string end_date(close_date);
  const auto *exit_fills = member(order, "exit_fills");
  const Array *exits = exit_fills != nullptr && exit_fills->is_array()
                           ? &std::get<Array>(*exit_fills)
                           : nullptr;
  const Value *last_exit =
      exits != nullptr && !exits->empty() ? &exits->back() : nullptr;
  if (end_date.empty()) {
    end_date = events.back().date;
  }
  const auto exit_source =
      last_exit == nullptr ? std::string{} : optional_text(*last_exit, "source");
  const auto exit_phase =
      close_date.empty() ? std::string{} : phase_from_source(exit_source);
  const auto close_reason = optional_text(order, "close_reason");
  const auto stop_loss = finite_or(order, "stop_loss", 0.0);
  const auto take_profit = finite_or(order, "take_profit", 0.0);
  std::size_t end_index = start_index;
  for (std::size_t index = start_index; index < events.size(); ++index) {
    const auto &event = events[index];
    if (event.date < open_date || event.date > end_date) {
      continue;
    }
    if (event.date == end_date && close_reason == "stop_loss") {
      const auto quote = is_long ? event.bid : event.ask;
      const bool has_quote = is_long ? event.has_bid : event.has_ask;
      if (has_quote && (is_long ? quote <= stop_loss : quote >= stop_loss)) {
        end_index = index;
        has_range = true;
        return {start_index, end_index};
      }
    } else if (event.date == end_date && close_reason == "take_profit") {
      const auto quote = is_long ? event.bid : event.ask;
      const bool has_quote = is_long ? event.has_bid : event.has_ask;
      if (has_quote &&
          (is_long ? quote >= take_profit : quote <= take_profit)) {
        end_index = index;
        has_range = true;
        return {start_index, end_index};
      }
    }
    if (event.date == end_date && !exit_phase.empty()) {
      if (event.phase == exit_phase) {
        end_index = index;
        has_range = true;
        return {start_index, end_index};
      }
      continue;
    }
    end_index = index;
  }
  has_range = true;
  return {start_index, end_index};
}

std::vector<Event> parse_events(const Value &result,
                                std::string_view fallback_pair) {
  std::vector<Event> events;
  const auto *decisions = member(result, "results");
  if (decisions == nullptr || !decisions->is_array()) {
    throw std::invalid_argument("Spread stress requires decision results.");
  }
  for (const auto &decision : std::get<Array>(*decisions)) {
    const auto *decision_pair = member(decision, "pair");
    if (decision_pair != nullptr && !decision_pair->is_null()) {
      std::string name;
      if (!text(decision_pair, name)) {
        throw std::invalid_argument("Spread stress decision pair is invalid.");
      }
      if (!fallback_pair.empty() && name != fallback_pair) {
        continue;
      }
    } else if (fallback_pair.empty()) {
      continue;
    }
    const auto *candle = member(decision, "candle");
    if (candle == nullptr || !candle->is_object()) {
      throw std::invalid_argument("Spread stress decision candle is invalid.");
    }
    Event event;
    if (!text(member(*candle, "price_date"), event.date)) {
      throw std::invalid_argument("Spread stress decision date is invalid.");
    }
    event.phase = optional_text(*candle, "intrabar_phase");
    const auto *bid = member(*candle, "bid_open");
    const auto *ask = member(*candle, "ask_open");
    if (bid != nullptr && !bid->is_null()) {
      event.has_bid = numeric(bid, event.bid);
      if (!event.has_bid) {
        throw std::invalid_argument("Spread stress bid quote is invalid.");
      }
    }
    if (ask != nullptr && !ask->is_null()) {
      event.has_ask = numeric(ask, event.ask);
      if (!event.has_ask) {
        throw std::invalid_argument("Spread stress ask quote is invalid.");
      }
    }
    if (event.has_bid && event.has_ask && event.ask >= event.bid) {
      event.spread = event.ask - event.bid;
      event.has_spread = true;
    }
    events.push_back(std::move(event));
  }
  return events;
}

std::uint64_t trade_id(const Value &order) {
  double id{};
  if (!numeric(member(order, "id"), id) || id < 0.0 ||
      std::floor(id) != id ||
      id > static_cast<double>(std::numeric_limits<std::uint64_t>::max())) {
    return 0;
  }
  return static_cast<std::uint64_t>(id);
}

void process_result(const Value &result, std::string_view fallback_pair,
                    double addition_pips, bool synthetic, Totals &totals) {
  const auto events = parse_events(result, fallback_pair);
  const auto *orders_value = member(result, "order_history");
  if (orders_value == nullptr || !orders_value->is_array()) {
    throw std::invalid_argument("Spread stress requires order history.");
  }
  for (const auto &order : std::get<Array>(*orders_value)) {
    if (!order.is_object() ||
        boolean(member(order, "portfolio_entry_rejected"))) {
      continue;
    }
    const auto signal = optional_text(order, "signal");
    const bool is_long = signal == "long";
    if (!is_long && signal != "short") {
      continue;
    }
    auto pair = optional_text(order, "pair", std::string(fallback_pair));
    if (pair.empty()) {
      throw std::invalid_argument("Spread stress order is missing its pair.");
    }
    if (!fallback_pair.empty() && pair != fallback_pair) {
      continue;
    }
    const auto open_date = entry_date(order);
    const auto close_date = optional_text(order, "close_date");
    bool has_range = false;
    const auto [start_index, end_index] =
        active_event_range(events, order, open_date, close_date, is_long,
                           has_range);
    double observed_entry_spread{};
    const bool has_entry_spread =
        entry_spread(events, order, open_date, observed_entry_spread);
    double minimum_spread = 0.0;
    double maximum_spread = 0.0;
    bool has_active_spread = false;
    if (has_range) {
      for (auto index = start_index; index <= end_index; ++index) {
        if (!events[index].has_spread) {
          continue;
        }
        if (!has_active_spread) {
          minimum_spread = maximum_spread = events[index].spread;
          has_active_spread = true;
        } else {
          minimum_spread = std::min(minimum_spread, events[index].spread);
          maximum_spread = std::max(maximum_spread, events[index].spread);
        }
      }
    }
    const bool has_observed = has_active_spread || has_entry_spread;
    if (has_observed) {
      ++totals.trades_with_observed_spread;
    } else if (!synthetic) {
      continue;
    }
    const auto size = finite_or(order, "position_size", 0.0);
    const auto closed_size = finite_or(order, "closed_position_size", 0.0);
    const auto remaining_size =
        finite_or(order, "remaining_position_size", 0.0);
    const auto multiplier = finite_or(order, "pnl_multiplier", 1.0);
    const auto entry_price = finite_or(order, "entry_price", 0.0);
    const auto stop_loss = finite_or(order, "stop_loss", 0.0);
    double baseline_pnl{};
    bool has_baseline = numeric(member(order, "realized_profit_loss"),
                                baseline_pnl);
    if (!has_baseline) {
      has_baseline = numeric(member(order, "profit_loss"), baseline_pnl);
    }
    const auto spread_addition = addition_pips * pip_size(pair);
    if (!std::isfinite(spread_addition)) {
      throw std::overflow_error("Spread addition overflowed.");
    }
    const auto spread_touched =
        [&]() {
          double extreme{};
          const auto *adverse = member(order, "adverse_extreme");
          const auto *price =
              adverse == nullptr ? nullptr : member(*adverse, "price");
          if (!numeric(price, extreme)) {
            return false;
          }
          const auto half = spread_addition / 2.0;
          return is_long ? extreme - half <= stop_loss
                         : extreme + half >= stop_loss;
        }();
    const auto triggered =
        spread_touched && optional_text(order, "close_reason") != "stop_loss" &&
        spread_addition > 0.0;
    const auto scenario_exit_size =
        triggered ? closed_size + remaining_size : closed_size;
    const auto entry_cost = spread_addition / 2.0 * size * multiplier;
    const auto exit_cost =
        spread_addition / 2.0 * scenario_exit_size * multiplier;
    double scenario_pnl = baseline_pnl;
    bool has_scenario = has_baseline;
    if (has_scenario) {
      scenario_pnl -= entry_cost + exit_cost;
      if (triggered) {
        double close_price{};
        const bool has_close =
            numeric(member(order, "close_price"), close_price);
        const auto direction = is_long ? 1.0 : -1.0;
        const auto price_change =
            has_close ? direction * (stop_loss - close_price)
                      : direction * (stop_loss - entry_price);
        scenario_pnl += price_change *
                        (closed_size > 0.0 ? closed_size : remaining_size) *
                        multiplier;
      }
    } else if (entry_cost > 0.0 || exit_cost > 0.0 || triggered) {
      scenario_pnl = -entry_cost - exit_cost;
      has_scenario = true;
      if (triggered) {
        const auto direction = is_long ? 1.0 : -1.0;
        scenario_pnl += direction * (stop_loss - entry_price) *
                        remaining_size * multiplier;
      }
    }
    if (!std::isfinite(entry_cost) || !std::isfinite(exit_cost) ||
        !std::isfinite(scenario_pnl)) {
      throw std::overflow_error("Spread stress calculation overflowed.");
    }
    totals.additional_entry_cost += entry_cost;
    totals.additional_exit_cost += exit_cost;
    totals.baseline_net_profit_loss += has_baseline ? baseline_pnl : 0.0;
    totals.scenario_net_profit_loss += has_scenario ? scenario_pnl : 0.0;
    totals.stop_loss_touched_count += spread_touched ? 1 : 0;
    totals.stop_loss_triggered_by_spread_count += triggered ? 1 : 0;
    const auto size_pips = pip_size(pair);
    TradeResult trade{
        .id = trade_id(order),
        .pair = pair,
        .has_entry_spread = has_entry_spread || synthetic,
        .has_minimum_spread = has_active_spread || synthetic,
        .has_maximum_spread = has_active_spread || synthetic,
        .entry_spread_pips =
            (has_entry_spread ? observed_entry_spread : 0.0) / size_pips,
        .minimum_spread_pips =
            (has_active_spread ? minimum_spread : 0.0) / size_pips,
        .maximum_spread_pips =
            (has_active_spread ? maximum_spread : 0.0) / size_pips,
        .scenario_minimum_spread_pips =
            (has_active_spread ? minimum_spread + spread_addition : 0.0) /
            size_pips,
        .scenario_maximum_spread_pips =
            (has_active_spread ? maximum_spread + spread_addition : 0.0) /
            size_pips,
        .additional_entry_cost = entry_cost,
        .additional_exit_cost = exit_cost,
        .stop_loss_touched = spread_touched,
        .stop_loss_triggered_by_spread = triggered,
        .has_baseline_profit_loss = has_baseline,
        .has_scenario_profit_loss = has_scenario,
        .baseline_profit_loss = baseline_pnl,
        .scenario_profit_loss = scenario_pnl,
        .synthetic = synthetic && !has_observed,
    };
    totals.trades.push_back(std::move(trade));
  }
}

void append_string(std::string_view value, std::string &output) {
  output.push_back('"');
  for (const auto character : value) {
    switch (character) {
    case '"':
      output += "\\\"";
      break;
    case '\\':
      output += "\\\\";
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
      output.push_back(character);
    }
  }
  output.push_back('"');
}

void append_number(double value, std::string &output) {
  if (!std::isfinite(value)) {
    throw std::overflow_error("Spread stress produced non-finite output.");
  }
  char buffer[64];
  const auto result =
      std::to_chars(buffer, buffer + sizeof(buffer), value,
                    std::chars_format::general,
                    std::numeric_limits<double>::max_digits10);
  if (result.ec != std::errc{}) {
    throw std::runtime_error("Unable to serialize spread stress results.");
  }
  output.append(buffer, result.ptr);
}

void serialize(const Totals &totals, double addition_pips, bool synthetic,
               std::string &output) {
  output = "{\"addition_pips\":";
  append_number(addition_pips, output);
  output += ",\"synthetic\":";
  output += synthetic ? "true" : "false";
  output += ",\"trades_with_observed_spread\":";
  output += std::to_string(totals.trades_with_observed_spread);
  output += ",\"additional_entry_cost\":";
  append_number(totals.additional_entry_cost, output);
  output += ",\"additional_exit_cost\":";
  append_number(totals.additional_exit_cost, output);
  output += ",\"baseline_net_profit_loss\":";
  append_number(totals.baseline_net_profit_loss, output);
  output += ",\"scenario_net_profit_loss\":";
  append_number(totals.scenario_net_profit_loss, output);
  output += ",\"stop_loss_touched_count\":";
  output += std::to_string(totals.stop_loss_touched_count);
  output += ",\"stop_loss_triggered_by_spread_count\":";
  output += std::to_string(totals.stop_loss_triggered_by_spread_count);
  output += ",\"trades\":[";
  for (std::size_t index = 0; index < totals.trades.size(); ++index) {
    if (index != 0) {
      output.push_back(',');
    }
    const auto &trade = totals.trades[index];
    output += "{\"order_id\":";
    output += std::to_string(trade.id);
    output += ",\"pair\":";
    append_string(trade.pair, output);
    output += ",\"entry_spread_pips\":";
    if (trade.has_entry_spread) {
      append_number(trade.entry_spread_pips, output);
    } else {
      output += "null";
    }
    output += ",\"minimum_spread_pips\":";
    if (trade.has_minimum_spread) {
      append_number(trade.minimum_spread_pips, output);
    } else {
      output += "null";
    }
    output += ",\"maximum_spread_pips\":";
    if (trade.has_maximum_spread) {
      append_number(trade.maximum_spread_pips, output);
    } else {
      output += "null";
    }
    output += ",\"scenario_minimum_spread_pips\":";
    if (trade.has_minimum_spread) {
      append_number(trade.scenario_minimum_spread_pips, output);
    } else {
      output += "null";
    }
    output += ",\"scenario_maximum_spread_pips\":";
    if (trade.has_maximum_spread) {
      append_number(trade.scenario_maximum_spread_pips, output);
    } else {
      output += "null";
    }
    output += ",\"additional_entry_cost\":";
    append_number(trade.additional_entry_cost, output);
    output += ",\"additional_exit_cost\":";
    append_number(trade.additional_exit_cost, output);
    output += ",\"stop_loss_touched\":";
    output += trade.stop_loss_touched ? "true" : "false";
    output += ",\"stop_loss_triggered_by_spread\":";
    output += trade.stop_loss_triggered_by_spread ? "true" : "false";
    output += ",\"baseline_profit_loss\":";
    if (trade.has_baseline_profit_loss) {
      append_number(trade.baseline_profit_loss, output);
    } else {
      output += "null";
    }
    output += ",\"scenario_profit_loss\":";
    if (trade.has_scenario_profit_loss) {
      append_number(trade.scenario_profit_loss, output);
    } else {
      output += "null";
    }
    output += ",\"synthetic\":";
    output += trade.synthetic ? "true" : "false";
    output.push_back('}');
  }
  output += "]}";
}

} // namespace

std::int32_t calculate_persisted_spread_stress(
    std::string_view persisted_results_json, double addition_pips,
    bool synthetic_spread, std::string &output_json) {
  if (persisted_results_json.empty() || !std::isfinite(addition_pips) ||
      addition_pips < 0.0) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  Value envelope;
  envelope = nikaido::json::parse_persisted_json(persisted_results_json);
  if (!envelope.is_object()) {
    return NKB_STATUS_INVALID_VALUE;
  }
  Totals totals;
  const auto *pair_runs = member(envelope, "pair_runs");
  if (pair_runs != nullptr && pair_runs->is_array()) {
    for (const auto &pair_run : std::get<Array>(*pair_runs)) {
      std::string pair;
      if (!text(member(pair_run, "pair_name"), pair) || pair.empty()) {
        return NKB_STATUS_INVALID_VALUE;
      }
      const auto *result = member(pair_run, "result");
      if (result == nullptr || !result->is_object()) {
        return NKB_STATUS_INVALID_VALUE;
      }
      process_result(*result, pair, addition_pips, synthetic_spread, totals);
    }
  } else {
    const auto *result = member(envelope, "result");
    if (result == nullptr || !result->is_object()) {
      return NKB_STATUS_INVALID_VALUE;
    }
    process_result(*result, optional_text(*result, "pair"), addition_pips,
                   synthetic_spread, totals);
  }
  if (totals.trades_with_observed_spread == 0 && !synthetic_spread) {
    return NKB_STATUS_NO_OBSERVED_SPREAD;
  }
  if (!std::isfinite(totals.additional_entry_cost) ||
      !std::isfinite(totals.additional_exit_cost) ||
      !std::isfinite(totals.baseline_net_profit_loss) ||
      !std::isfinite(totals.scenario_net_profit_loss)) {
    return NKB_STATUS_OVERFLOW;
  }
  serialize(totals, addition_pips, synthetic_spread, output_json);
  return NKB_STATUS_OK;
}

} // namespace nikaido::evaluation
