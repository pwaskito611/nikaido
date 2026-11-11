#include "BacktestResultSerializer.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <ctime>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace nikaido::backtest::process {
namespace {

using JsonFields = std::vector<std::pair<std::string, std::string>>;

std::string quote(std::string_view value) {
  constexpr std::string_view hex = "0123456789abcdef";
  std::string output;
  output.reserve(value.size() + 2);
  output.push_back('"');
  for (const auto raw_character : value) {
    const auto character = static_cast<unsigned char>(raw_character);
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
  return output;
}

std::string number(double value) {
  if (!std::isfinite(value)) {
    return "null";
  }
  std::array<char, 64> buffer{};
  const auto [end, error] = std::to_chars(
      buffer.data(), buffer.data() + buffer.size(), value,
      std::chars_format::general, std::numeric_limits<double>::max_digits10);
  if (error != std::errc{}) {
    throw std::runtime_error("Native result number serialization failed.");
  }
  return std::string(buffer.data(), end);
}

std::string integer(std::uint64_t value) { return std::to_string(value); }

std::string boolean(bool value) { return value ? "true" : "false"; }

std::string object(const JsonFields &fields) {
  std::string output = "{";
  for (std::size_t index = 0; index < fields.size(); ++index) {
    if (index != 0) {
      output.push_back(',');
    }
    output += quote(fields[index].first);
    output.push_back(':');
    output += fields[index].second;
  }
  output.push_back('}');
  return output;
}

std::string array(const std::vector<std::string> &values) {
  std::string output = "[";
  for (std::size_t index = 0; index < values.size(); ++index) {
    if (index != 0) {
      output.push_back(',');
    }
    output += values[index];
  }
  output.push_back(']');
  return output;
}

std::string timestamp(const char *value) {
  const std::string_view text(value);
  return quote(text.substr(0, std::min<std::size_t>(text.size(), 19)));
}

std::string timestamp_micros(std::int64_t value) {
  const auto seconds = static_cast<std::time_t>(value / 1'000'000);
  std::tm parsed{};
#if defined(_WIN32)
  if (gmtime_s(&parsed, &seconds) != 0) {
    throw std::runtime_error("Native result timestamp is out of range.");
  }
#else
  if (gmtime_r(&seconds, &parsed) == nullptr) {
    throw std::runtime_error("Native result timestamp is out of range.");
  }
#endif
  std::array<char, 20> buffer{};
  if (std::strftime(buffer.data(), buffer.size(), "%Y-%m-%d %H:%M:%S",
                    &parsed) == 0) {
    throw std::runtime_error("Native result timestamp formatting failed.");
  }
  return quote(buffer.data());
}

std::string signal_name(std::int32_t signal) {
  switch (signal) {
  case 0:
    return "none";
  case 1:
    return "long";
  case 2:
    return "short";
  default:
    throw std::runtime_error("Native result contains an unsupported signal.");
  }
}

std::string phase_name(std::int32_t phase) {
  static constexpr std::array<std::string_view, 7> names{
      "open", "low", "mid_low", "midpoint", "mid_high", "high", "close"};
  if (phase < 0 || static_cast<std::size_t>(phase) >= names.size()) {
    throw std::runtime_error("Native result contains an unsupported phase.");
  }
  return std::string(names[static_cast<std::size_t>(phase)]);
}

std::string price_source(std::int32_t source) {
  static constexpr std::array<std::string_view, 21> names{
      "open", "low", "mid_low", "midpoint", "mid_high", "high", "close",
      "bid_open", "bid_low", "bid_mid_low", "bid_midpoint", "bid_mid_high",
      "bid_high", "bid_close", "ask_open", "ask_low", "ask_mid_low",
      "ask_midpoint", "ask_mid_high", "ask_high", "ask_close"};
  if (source < 0 || static_cast<std::size_t>(source) >= names.size()) {
    throw std::runtime_error("Native result contains an unsupported price source.");
  }
  return std::string(names[static_cast<std::size_t>(source)]);
}

std::string fill_price_source(std::int32_t source, std::int32_t phase) {
  switch (source) {
  case 1:
    return "bid_" + phase_name(phase);
  case 2:
    return "ask_" + phase_name(phase);
  case 3:
    return phase_name(phase);
  case 4:
    return "stop_loss";
  case 5:
    return "take_profit";
  default:
    throw std::runtime_error("Native result contains an unsupported fill source.");
  }
}

std::string exit_reason(std::int32_t reason) {
  switch (reason) {
  case 1:
    return "stop_loss";
  case 2:
    return "take_profit";
  case 3:
    return "close";
  default:
    throw std::runtime_error("Native result contains an unsupported exit reason.");
  }
}

std::string entry_status(std::int32_t status) {
  switch (status) {
  case 0:
    return "null";
  case 1:
    return quote("filled");
  case 2:
    return quote("partially_filled");
  case 3:
    return quote("pending");
  case 4:
    return quote("rejected");
  case 5:
    return quote("cancelled");
  default:
    throw std::runtime_error("Native result contains an unsupported entry status.");
  }
}

std::string rejection_reason(std::int32_t reason) {
  switch (reason) {
  case 0:
    return "null";
  case 1:
    return quote("minimum_quantity");
  case 2:
    return quote("insufficient_initial_margin");
  default:
    throw std::runtime_error("Native result contains an unsupported rejection reason.");
  }
}

std::string fill_status(std::int32_t status) {
  switch (status) {
  case 1:
    return "filled";
  case 2:
    return "partially_filled";
  default:
    throw std::runtime_error("Native result contains an unsupported fill status.");
  }
}

std::string excursion_source(std::int32_t source) {
  static constexpr std::array<std::string_view, 6> names{
      "low", "high", "bid_low", "bid_high", "ask_low", "ask_high"};
  if (source < 0 || static_cast<std::size_t>(source) >= names.size()) {
    throw std::runtime_error("Native result contains an unsupported excursion source.");
  }
  return std::string(names[static_cast<std::size_t>(source)]);
}

std::string volume_type(std::int32_t type) {
  switch (type) {
  case 0:
    return "null";
  case 1:
    return quote("traded");
  case 2:
    return quote("tick");
  default:
    return quote("unknown");
  }
}

constexpr std::array<std::string_view, 7> cost_names{
    "commission", "exchange_fee", "clearing_fee", "regulatory_fee",
    "transaction_tax", "borrow_fee", "financing_fee"};

std::string trade_costs(const double *values) {
  JsonFields fields;
  for (std::size_t index = 0; index < cost_names.size(); ++index) {
    if (values[index] > 0.0) {
      fields.emplace_back(std::string(cost_names[index]), number(values[index]));
    }
  }
  return object(fields);
}

std::string all_trade_costs(const double *values) {
  JsonFields fields;
  for (std::size_t index = 0; index < cost_names.size(); ++index) {
    fields.emplace_back(std::string(cost_names[index]), number(values[index]));
  }
  return object(fields);
}

std::string observation(double price, const char *date, std::string source,
                        std::optional<double> distance = std::nullopt) {
  JsonFields fields{
      {"price", number(price)},
      {"date", timestamp(date)},
      {"source", quote(source)},
  };
  if (distance) {
    fields.emplace_back("distance", number(*distance));
  }
  return object(fields);
}

std::string candle_json(const NkbBacktestInputCandle &source,
                        const NkbBacktestRuntimeDecision &decision,
                        std::uint64_t pair_id, std::uint64_t timeframe_id) {
  const auto bid = number(decision.bid);
  const auto ask = number(decision.ask);
  const auto mid = number(decision.mid);
  return object({
      {"id", integer(source.id)},
      {"pair_id", integer(pair_id)},
      {"timeframe_type_id", integer(timeframe_id)},
      {"price_date", timestamp(source.timestamp)},
      {"open", mid},
      {"high", mid},
      {"low", mid},
      {"close", mid},
      {"mid_low", mid},
      {"midpoint", mid},
      {"mid_high", mid},
      {"source_high", number(decision.source_high)},
      {"source_low", number(decision.source_low)},
      {"bid_open", bid},
      {"bid_high", bid},
      {"bid_low", bid},
      {"bid_close", bid},
      {"bid_mid_low", bid},
      {"bid_midpoint", bid},
      {"bid_mid_high", bid},
      {"ask_open", ask},
      {"ask_high", ask},
      {"ask_low", ask},
      {"ask_close", ask},
      {"ask_mid_low", ask},
      {"ask_midpoint", ask},
      {"ask_mid_high", ask},
      {"volume", number(decision.volume)},
      {"volume_type", volume_type(decision.volume_type)},
      {"intrabar_phase", quote(phase_name(decision.phase))},
  });
}

std::string decision_json(const NkbBacktestInputCandle &source,
                          const NkbBacktestRuntimeDecision &decision,
                          std::uint64_t pair_id, std::uint64_t timeframe_id,
                          std::string_view quantity_unit) {
  const auto status = entry_status(decision.entry_status);
  const bool entered = decision.signal != 0 && decision.entry_status != 4;
  return object({
      {"candle", candle_json(source, decision, pair_id, timeframe_id)},
      {"result", boolean(entered)},
      {"signal", quote(signal_name(decision.signal))},
      {"quantity", decision.has_quantity == 1 ? number(decision.quantity) : "null"},
      {"quantity_unit", quote(quantity_unit)},
      {"stop_loss", decision.has_stop_loss == 1 ? number(decision.stop_loss) : "null"},
      {"take_profit", decision.has_take_profit == 1 ? number(decision.take_profit) : "null"},
      {"entry_order_status", status},
      {"entry_limit_price", "null"},
      {"entry_rejection_reason", rejection_reason(decision.rejection_reason)},
  });
}

struct OrderObservations {
  std::string adverse{"null"};
  std::string favorable{"null"};
  std::string stop_loss_distance{"null"};
  std::string take_profit_distance{"null"};
};

std::string entry_fill_json(const NkbBacktestRuntimeFill &fill) {
  JsonFields fields{
      {"quantity", number(fill.quantity)},
      {"price", number(fill.price)},
      {"date", timestamp(fill.timestamp)},
      {"source", quote(price_source(fill.price_source))},
      {"requested_quantity", number(fill.requested_quantity)},
      {"remaining_quantity", number(fill.remaining_quantity)},
      {"fill_ratio", number(fill.fill_ratio)},
      {"status", quote(fill_status(fill.status))},
  };
  const auto costs = trade_costs(fill.trade_costs);
  if (costs != "{}") {
    fields.emplace_back("trade_costs", costs);
  }
  return object(fields);
}

std::string exit_fill_json(const NkbBacktestRuntimeFill &fill) {
  JsonFields fields{
      {"quantity", number(fill.quantity)},
      {"price", number(fill.price)},
      {"date", timestamp(fill.timestamp)},
      {"source", quote(fill_price_source(fill.price_source, fill.phase))},
      {"reason", quote(exit_reason(fill.reason))},
      {"requested_quantity", number(fill.requested_quantity)},
      {"remaining_quantity", number(fill.remaining_quantity)},
      {"fill_ratio", number(fill.fill_ratio)},
      {"status", quote(fill_status(fill.status))},
      {"profit_loss", number(fill.net_profit_loss)},
      {"capital_after", number(fill.capital_after)},
  };
  const auto costs = trade_costs(fill.trade_costs);
  if (costs != "{}") {
    fields.emplace_back("gross_profit_loss", number(fill.gross_profit_loss));
    fields.emplace_back("trade_costs", costs);
  }
  return object(fields);
}

std::string entry_order_status(const NkbBacktestRuntimeOrder &order) {
  const auto filled = std::max(
      0.0, order.requested_position_size - order.remaining_entry_quantity -
               order.cancelled_entry_quantity);
  if (order.remaining_entry_quantity > 1e-12) {
    return filled > 0.0 ? "partially_filled" : "pending";
  }
  if (order.cancelled_entry_quantity > 1e-12) {
    return filled > 0.0 ? "partially_filled" : "cancelled";
  }
  return "filled";
}

std::string exit_order_status(const NkbBacktestRuntimeOrder &order) {
  if (order.remaining_position_size <= 1e-12 && order.closed_position_size > 0.0) {
    return "filled";
  }
  if (order.pending_exit_reason != 0) {
    return order.closed_position_size > 0.0 ? "partially_filled" : "pending";
  }
  if (order.cancelled_exit_quantity > 0.0) {
    return order.closed_position_size > 0.0 ? "partially_filled" : "cancelled";
  }
  return order.closed_position_size > 0.0 ? "partially_filled" : "not_requested";
}

std::string order_json(const NkbBacktestRuntimeOrder &order,
                       std::span<const NkbBacktestRuntimeFill> fills,
                       const OrderObservations &observations,
                       std::string_view quantity_unit) {
  std::vector<std::string> entry_fills;
  std::vector<std::string> exit_fills;
  for (const auto &fill : fills) {
    if (fill.order_id != order.id) {
      continue;
    }
    if (fill.kind == 0) {
      entry_fills.push_back(entry_fill_json(fill));
    } else if (fill.kind == 1) {
      exit_fills.push_back(exit_fill_json(fill));
    } else {
      throw std::runtime_error("Native result contains an unsupported fill kind.");
    }
  }
  const auto open_date = timestamp(order.open_timestamp);
  const auto close_date = order.close_timestamp[0] == '\0'
                              ? "null"
                              : timestamp(order.close_timestamp);
  const auto close_reason = order.close_reason == 0
                                ? "null"
                                : quote(exit_reason(order.close_reason));
  return object({
      {"id", integer(order.id)},
      {"signal", quote(signal_name(order.signal))},
      {"open_date", open_date},
      {"entry_order_type", quote("market")},
      {"entry_status", quote(entry_order_status(order))},
      {"entry_requested_quantity", number(order.requested_position_size)},
      {"entry_filled_quantity", number(order.position_size)},
      {"entry_remaining_quantity", number(order.remaining_entry_quantity)},
      {"entry_fill_ratio", number(order.requested_position_size > 0.0 ? order.position_size / order.requested_position_size : 0.0)},
      {"exit_filled_quantity", number(order.closed_position_size)},
      {"exit_remaining_quantity", number(order.remaining_position_size)},
      {"exit_fill_ratio", number(order.position_size > 0.0 ? order.closed_position_size / order.position_size : 0.0)},
      {"exit_status", quote(exit_order_status(order))},
      {"requested_entry_price", "null"},
      {"close_date", close_date},
      {"entry_price", number(order.entry_price)},
      {"entry_price_source", quote(price_source(order.entry_price_source))},
      {"stop_loss", number(order.stop_loss)},
      {"take_profit", number(order.take_profit)},
      {"close_reason", close_reason},
      {"close_price", order.is_closed == 1 ? number(order.close_price) : "null"},
      {"closest_to_stop_loss", observations.stop_loss_distance},
      {"closest_to_take_profit", observations.take_profit_distance},
      {"adverse_extreme", observations.adverse},
      {"favorable_extreme", observations.favorable},
      {"risk_amount", number(order.risk_amount)},
      {"requested_risk_amount", number(order.requested_risk_amount)},
      {"requested_initial_margin", number(order.requested_initial_margin)},
      {"decision_date", open_date},
      {"strategy_quantity", number(order.strategy_quantity)},
      {"quantity_unit", quote(quantity_unit)},
      {"quantity_multiplier", number(order.quantity_multiplier)},
      {"pnl_multiplier", number(order.pnl_multiplier)},
      {"position_size", number(order.position_size)},
      {"requested_position_size", number(order.requested_position_size)},
      {"remaining_entry_quantity", number(order.remaining_entry_quantity)},
      {"remaining_position_size", number(order.remaining_position_size)},
      {"closed_position_size", number(order.closed_position_size)},
      {"cancelled_entry_quantity", number(order.cancelled_entry_quantity)},
      {"cancelled_exit_quantity", number(order.cancelled_exit_quantity)},
      {"entry_fills", array(entry_fills)},
      {"exit_fills", array(exit_fills)},
      {"realized_profit_loss", number(order.realized_profit_loss)},
      {"gross_realized_profit_loss", number(order.gross_realized_profit_loss)},
      {"trade_costs", all_trade_costs(order.trade_cost_totals)},
      {"capital_at_open", number(order.capital_at_open)},
      {"profit_loss", order.is_closed == 1 ? number(order.profit_loss) : "null"},
      {"capital_after_close", order.is_closed == 1 ? number(order.capital_after_close) : "null"},
  });
}

} // namespace

std::string serialize_persisted_result(
    const repository::MarketDataSnapshot &snapshot,
    std::uint64_t timeframe_type_id, const std::string &from,
    const std::string &to, const std::string &execution_config_json,
    const NkbBacktestRuntimeConfig &config,
    const NkbBacktestRuntimeResult &result,
    std::span<const NkbBacktestRuntimeDecision> decisions,
    std::span<const NkbBacktestRuntimeOrder> orders,
    std::span<const NkbBacktestRuntimeFill> fills,
    std::span<const NkbBacktestRuntimeCashFlow> cash_flows) {
  const auto quantity_unit = snapshot.quantity_unit;
  const auto quantity_multiplier = quantity_unit == "units" ? 1.0 : snapshot.contract_size;
  const auto units_per_lot = quantity_unit == "lot" ? snapshot.contract_size : 1.0;
  const auto from_second = from.substr(0, 19);
  std::vector<std::string> persisted_decisions;
  persisted_decisions.reserve(decisions.size());
  std::unordered_map<std::uint64_t, OrderObservations> observations;
  for (std::size_t index = 0; index < decisions.size(); ++index) {
    const auto &decision = decisions[index];
    if (decision.observation_order_id != 0) {
      auto &target = observations[decision.observation_order_id];
      if (decision.update_adverse == 1) {
        target.adverse = observation(decision.adverse_price, decision.timestamp,
                                     excursion_source(decision.adverse_source));
      }
      if (decision.update_favorable == 1) {
        target.favorable = observation(decision.favorable_price, decision.timestamp,
                                       excursion_source(decision.favorable_source));
      }
      if (decision.has_observed_price == 1 && decision.update_stop_loss_distance == 1) {
        target.stop_loss_distance = observation(
            decision.observed_price, decision.timestamp,
            price_source(decision.observed_price_source),
            decision.stop_loss_distance);
      }
      if (decision.has_observed_price == 1 && decision.update_take_profit_distance == 1) {
        target.take_profit_distance = observation(
            decision.observed_price, decision.timestamp,
            price_source(decision.observed_price_source),
            decision.take_profit_distance);
      }
    }
    const auto candle_index = index / 7;
    if (candle_index >= snapshot.candles.size()) {
      throw std::runtime_error("Native result contains a decision without a candle.");
    }
    const std::string_view candle_date(snapshot.candles[candle_index].timestamp);
    if (decision.is_active == 1 && candle_date.substr(0, 19) >= from_second) {
      persisted_decisions.push_back(decision_json(
          snapshot.candles[candle_index], decision, snapshot.market_pair_id,
          timeframe_type_id, quantity_unit));
    }
  }

  std::vector<std::string> persisted_orders;
  persisted_orders.reserve(orders.size());
  for (const auto &order : orders) {
    persisted_orders.push_back(order_json(order, fills, observations[order.id],
                                          quantity_unit));
  }

  std::vector<std::string> persisted_cash_flows;
  persisted_cash_flows.reserve(cash_flows.size());
  for (const auto &cash_flow : cash_flows) {
    if (cash_flow.event_type != 1) {
      throw std::runtime_error("Native result contains an unsupported cash-flow event.");
    }
    persisted_cash_flows.push_back(object({
        {"event_id", std::to_string(cash_flow.event_id)},
        {"event_type", quote("dividend_adjustment")},
        {"ex_date", cash_flow.ex_date_timestamp_micros > 0
                        ? timestamp_micros(cash_flow.ex_date_timestamp_micros)
                        : "null"},
        {"recognized_at", timestamp_micros(cash_flow.timestamp_micros)},
        {"order_id", integer(cash_flow.order_id)},
        {"quantity", number(cash_flow.quantity)},
        {"amount_per_unit", number(cash_flow.amount_per_unit)},
        {"amount", number(cash_flow.amount)},
    }));
  }

  const auto pair = snapshot.base + "/" + snapshot.quote;
  return object({
      {"pair", quote(pair)},
      {"timeframe", quote(snapshot.timeframe_name)},
      {"from", quote(from_second)},
      {"to", quote(to.substr(0, 19))},
      {"initial_capital", number(config.initial_capital)},
      {"quantity_unit", quote(quantity_unit)},
      {"units_per_lot", number(units_per_lot)},
      {"quantity_multiplier", number(quantity_multiplier)},
      {"ending_capital", number(result.ending_capital)},
      {"cash_flows", array(persisted_cash_flows)},
      {"cash_flow_total", number(result.total_cash_flows)},
      {"results", array(persisted_decisions)},
      {"order_history", array(persisted_orders)},
      {"execution_config", execution_config_json},
  });
}

} // namespace nikaido::backtest::process