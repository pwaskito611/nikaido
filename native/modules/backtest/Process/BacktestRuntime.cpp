#include "modules/backtest/Process/BacktestRuntime.hpp"

#include "modules/backtest/Process/CandleCapacity.hpp"
#include "modules/backtest/Process/CapitalAccounting.hpp"
#include "modules/backtest/Process/CashFlowAmount.hpp"
#include "modules/backtest/Process/CashFlowEligibility.hpp"
#include "modules/backtest/Process/DynamicSlippage.hpp"
#include "modules/backtest/Process/EntryFillAccounting.hpp"
#include "modules/backtest/Process/EntryNotionalDays.hpp"
#include "modules/backtest/Process/ExcursionExtremes.hpp"
#include "modules/backtest/Process/EntryPreparation.hpp"
#include "modules/backtest/Process/ExitFillAccounting.hpp"
#include "modules/backtest/Process/IntrabarSimulation.hpp"
#include "modules/backtest/Process/OrderExecution.hpp"
#include "modules/backtest/Process/PartialFill.hpp"
#include "modules/backtest/Process/RandomSlippage.hpp"
#include "modules/backtest/Process/SlippagePrice.hpp"
#include "modules/backtest/Process/TradeCostTotals.hpp"
#include "modules/backtest/Process/TradeCosts.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>
#include <vector>

namespace nikaido::backtest {
namespace {

constexpr std::uint64_t event_count_per_candle = 7;
constexpr std::size_t cost_component_count = 7;
constexpr std::size_t transaction_component_count = 5;
constexpr double quantity_epsilon = 1e-12;
constexpr double strategy_scale = 100'000'000.0;
constexpr std::size_t timestamp_capacity = 32;

struct RuntimeOrder {
  NkbBacktestRuntimeOrder value{};
  std::array<std::array<std::int32_t, cost_component_count>, 2> charged{};
  std::vector<NkbBacktestEntryLot> entry_lots;
  std::int32_t pending_exit_reason = 0;
  double pending_exit_quantity = 0.0;
  bool has_adverse_extreme = false;
  double adverse_extreme = 0.0;
  bool has_favorable_extreme = false;
  double favorable_extreme = 0.0;
  bool has_stop_loss_distance = false;
  double stop_loss_distance = 0.0;
  double closest_stop_loss_price = 0.0;
  std::int32_t closest_stop_loss_source = 0;
  bool has_take_profit_distance = false;
  double take_profit_distance = 0.0;
  double closest_take_profit_price = 0.0;
  std::int32_t closest_take_profit_source = 0;
};

std::int32_t status_from_execution_error(OrderExecutionError error) {
  return error == OrderExecutionError::invalid_argument
             ? NKB_STATUS_INVALID_ARGUMENT
             : NKB_STATUS_INVALID_VALUE;
}

std::int32_t status_from_dynamic_slippage_error(DynamicSlippageError error) {
  switch (error) {
  case DynamicSlippageError::invalid_input:
    return NKB_STATUS_INVALID_ARGUMENT;
  case DynamicSlippageError::invalid_candle_range:
    return NKB_STATUS_INVALID_CANDLE_RANGE;
  case DynamicSlippageError::invalid_volume:
    return NKB_STATUS_INVALID_TRADED_VOLUME;
  case DynamicSlippageError::invalid_spread:
    return NKB_STATUS_INVALID_SPREAD;
  case DynamicSlippageError::unsupported_volume:
    return NKB_STATUS_UNSUPPORTED_VALUE;
  case DynamicSlippageError::overflow:
    return NKB_STATUS_OVERFLOW;
  }
  return NKB_STATUS_INTERNAL_ERROR;
}

bool valid_flag(std::int32_t value) { return value == 0 || value == 1; }

std::int32_t adjust_capital(double &capital, const double *adjustments,
                            std::uint64_t count) {
  double updated = 0.0;
  const auto status =
      apply_capital_adjustments(capital, adjustments, count, updated);
  if (status == NKB_STATUS_OK) {
    capital = updated;
  }
  return status;
}

std::int32_t
update_cost_totals(NkbBacktestRuntimeOrder &order,
                   const std::array<double, cost_component_count> &costs) {
  std::array<double, cost_component_count> updated{};
  const auto status = accumulate_trade_cost_totals(
      order.trade_cost_totals, costs.data(), costs.size(), updated.data());
  if (status == NKB_STATUS_OK) {
    std::copy(updated.begin(), updated.end(), order.trade_cost_totals);
  }
  return status;
}

bool valid_config(const NkbBacktestRuntimeConfig &config) {
  if (config.from_timestamp_micros > config.to_timestamp_micros ||
      config.active_from_minute < 0 || config.active_from_minute > 1439 ||
      config.active_until_minute < 0 || config.active_until_minute > 1439 ||
      (config.excluded_weekdays_mask & ~0x7fu) != 0 ||
      !std::isfinite(config.initial_capital) || config.initial_capital <= 0.0 ||
      !std::isfinite(config.quantity_step) || config.quantity_step <= 0.0 ||
      !std::isfinite(config.minimum_quantity) ||
      config.minimum_quantity <= 0.0 ||
      !std::isfinite(config.quantity_multiplier) ||
      config.quantity_multiplier <= 0.0 ||
      !std::isfinite(config.pnl_per_price_unit) ||
      config.pnl_per_price_unit <= 0.0 ||
      !std::isfinite(config.initial_margin_rate) ||
      config.initial_margin_rate < 0.0 || config.initial_margin_rate > 100.0 ||
      !valid_flag(config.partial_fill_enabled) ||
      config.partial_fill_mode < 0 || config.partial_fill_mode > 1 ||
      config.unfilled_order_policy < 0 || config.unfilled_order_policy > 1 ||
      !std::isfinite(config.partial_fill_ratio) ||
      config.partial_fill_ratio <= 0.0 || config.partial_fill_ratio > 1.0 ||
      !std::isfinite(config.max_participation_rate) ||
      config.max_participation_rate < 0.0 ||
      config.max_participation_rate > 1.0 ||
      !valid_flag(config.slippage_enabled) || config.slippage_mode < 0 ||
      config.slippage_mode > 2 || config.slippage_direction < 0 ||
      config.slippage_direction > 1 || config.slippage_distribution < 0 ||
      config.slippage_distribution > 1 || !std::isfinite(config.pip_size) ||
      config.pip_size <= 0.0 || !std::isfinite(config.fixed_slippage) ||
      config.fixed_slippage < 0.0 || !std::isfinite(config.minimum_slippage) ||
      config.minimum_slippage < 0.0 ||
      !std::isfinite(config.maximum_slippage) ||
      config.maximum_slippage < config.minimum_slippage ||
      !std::isfinite(config.slippage_mean) ||
      !std::isfinite(config.slippage_standard_deviation) ||
      config.slippage_standard_deviation < 0.0 ||
      !std::isfinite(config.base_slippage) || config.base_slippage < 0.0 ||
      !std::isfinite(config.volatility_factor) ||
      config.volatility_factor < 0.0 ||
      !std::isfinite(config.volume_impact_factor) ||
      config.volume_impact_factor < 0.0 ||
      !std::isfinite(config.spread_factor) || config.spread_factor < 0.0 ||
      !valid_flag(config.trade_costs_enabled) ||
      !valid_flag(config.cash_flows_enabled)) {
    return false;
  }
  if (config.slippage_mode == 2 &&
      (config.slippage_mean < config.minimum_slippage ||
       config.slippage_mean > config.maximum_slippage)) {
    return false;
  }

  for (std::size_t index = 0; index < cost_component_count; ++index) {
    if (!std::isfinite(config.trade_cost_rates[index]) ||
        config.trade_cost_rates[index] < 0.0 ||
        !valid_flag(config.trade_cost_component_enabled[index]) ||
        config.trade_cost_applies_to[index] < 0 ||
        config.trade_cost_applies_to[index] > 2 ||
        config.trade_cost_methods[index] < 0 ||
        config.trade_cost_methods[index] > 3 ||
        (index < transaction_component_count &&
         config.trade_cost_methods[index] > 2) ||
        (index >= transaction_component_count &&
         config.trade_cost_methods[index] != 3)) {
      return false;
    }
  }
  return true;
}

void copy_timestamp(char *destination, const char *source) {
  const auto length = std::strlen(source);
  std::memcpy(destination, source, length);
  destination[length] = '\0';
}

bool timestamp_parts(const char *timestamp, int &year, unsigned &month,
                     unsigned &day, int &minute) {
  if (timestamp == nullptr ||
      std::memchr(timestamp, '\0', timestamp_capacity) == nullptr ||
      std::strlen(timestamp) < 16 || timestamp[4] != '-' ||
      timestamp[7] != '-' || timestamp[10] != ' ' || timestamp[13] != ':') {
    return false;
  }
  const auto digit = [](char character) {
    return character >= '0' && character <= '9';
  };
  for (const int index : {0, 1, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15}) {
    if (!digit(timestamp[index])) {
      return false;
    }
  }
  year = (timestamp[0] - '0') * 1000 + (timestamp[1] - '0') * 100 +
         (timestamp[2] - '0') * 10 + timestamp[3] - '0';
  month = static_cast<unsigned>((timestamp[5] - '0') * 10 + timestamp[6] - '0');
  day = static_cast<unsigned>((timestamp[8] - '0') * 10 + timestamp[9] - '0');
  const auto hour = (timestamp[11] - '0') * 10 + timestamp[12] - '0';
  const auto minute_value = (timestamp[14] - '0') * 10 + timestamp[15] - '0';
  const std::chrono::year_month_day date{std::chrono::year{year},
                                         std::chrono::month{month},
                                         std::chrono::day{day}};
  if (!date.ok() || hour > 23 || minute_value > 59) {
    return false;
  }
  minute = hour * 60 + minute_value;
  return true;
}

bool event_is_active(const NkbBacktestInputCandle &candle,
                     const NkbBacktestRuntimeConfig &config) {
  if (candle.timestamp_micros < config.from_timestamp_micros ||
      candle.timestamp_micros > config.to_timestamp_micros) {
    return false;
  }
  int year = 0;
  unsigned month = 0;
  unsigned day = 0;
  int minute = 0;
  if (!timestamp_parts(candle.timestamp, year, month, day, minute)) {
    return false;
  }
  const auto date =
      std::chrono::sys_days{std::chrono::year{year} /
                            std::chrono::month{month} / std::chrono::day{day}};
  const auto weekday = std::chrono::weekday{date}.iso_encoding();
  if ((config.excluded_weekdays_mask & (1u << (weekday - 1))) != 0) {
    return false;
  }
  return config.active_from_minute <= config.active_until_minute
             ? minute >= config.active_from_minute &&
                   minute <= config.active_until_minute
             : minute >= config.active_from_minute ||
                   minute <= config.active_until_minute;
}

std::uint32_t next_random(std::uint32_t &state) {
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}

double unit_random(std::uint32_t &state) {
  return static_cast<double>(next_random(state)) /
         static_cast<double>(std::numeric_limits<std::uint32_t>::max());
}

std::int32_t execution_price_source(std::int32_t phase, bool is_ask,
                                    double quote) {
  return std::isfinite(quote) ? (is_ask ? 14 : 7) + phase : phase;
}

double point_side_price(const NkbIntrabarPoint &point, bool is_ask) {
  const auto side = is_ask ? point.ask : point.bid;
  return std::isfinite(side) ? side : point.mid;
}

std::int32_t calculate_slippage(const NkbBacktestRuntimeConfig &config,
                                const NkbIntrabarPoint &point,
                                const NkbCandle &source_candle,
                                double reference_price, double quantity,
                                bool is_entry, bool is_buy,
                                std::uint32_t &random_state,
                                double &execution_price) {
  if (config.slippage_enabled == 0 || quantity <= 0.0) {
    execution_price = reference_price;
    return NKB_STATUS_OK;
  }
  double slippage_pips = config.fixed_slippage;
  auto execution_candle = source_candle;
  execution_candle.bid_open = point.bid;
  execution_candle.bid_high = point.bid;
  execution_candle.bid_low = point.bid;
  execution_candle.bid_close = point.bid;
  execution_candle.ask_open = point.ask;
  execution_candle.ask_high = point.ask;
  execution_candle.ask_low = point.ask;
  execution_candle.ask_close = point.ask;
  if (config.slippage_mode == 1) {
    const NkbDynamicSlippageInput input{
        .filled_quantity = quantity,
        .pip_size = config.pip_size,
        .base_slippage = config.base_slippage,
        .volatility_factor = config.volatility_factor,
        .volume_impact_factor = config.volume_impact_factor,
        .spread_factor = config.spread_factor,
        .maximum_slippage = config.maximum_slippage,
        .source_high = point.source_high,
        .source_low = point.source_low,
        .volume = point.volume,
        .bid_open = execution_candle.bid_open,
        .ask_open = execution_candle.ask_open,
        .bid_close = execution_candle.bid_close,
        .ask_close = execution_candle.ask_close,
        .volume_type = point.volume_type,
        .is_entry = is_entry ? 1 : 0,
    };
    const auto value = dynamic_slippage_pips(input);
    if (!value) {
      return status_from_dynamic_slippage_error(value.error());
    }
    slippage_pips = *value;
  } else if (config.slippage_mode == 2) {
    const NkbBacktestRandomSlippageInput input{
        .minimum_slippage = config.minimum_slippage,
        .maximum_slippage = config.maximum_slippage,
        .mean = config.slippage_mean,
        .standard_deviation = config.slippage_standard_deviation,
        .uniform_first = unit_random(random_state),
        .uniform_second = unit_random(random_state),
        .distribution = config.slippage_distribution,
    };
    const auto value = sample_random_slippage(input);
    if (!value) {
      return value.error() == RandomSlippageError::invalid_input
                 ? NKB_STATUS_INVALID_VALUE
                 : NKB_STATUS_OVERFLOW;
    }
    slippage_pips = *value;
  }
  bool adverse = config.slippage_direction == 0;
  if (!adverse) {
    adverse = (next_random(random_state) & 1u) != 0;
  }
  const auto applied_buy = adverse ? is_buy : !is_buy;
  const auto value = apply_slippage(NkbBacktestSlippageInput{
      .reference_price = reference_price,
      .slippage_pips = slippage_pips,
      .pip_size = config.pip_size,
      .is_buy = applied_buy ? 1 : 0,
  });
  if (!value) {
    return value.error() == SlippagePriceError::invalid_input
               ? NKB_STATUS_INVALID_VALUE
               : NKB_STATUS_INVALID_EXECUTION_PRICE;
  }
  execution_price = *value;
  return NKB_STATUS_OK;
}

std::int32_t fill_quantity_for_event(double requested, double remaining,
                                     const NkbBacktestRuntimeConfig &config,
                                     const NkbIntrabarPoint &point,
                                     double &quantity) {
  const bool use_capacity =
      config.partial_fill_enabled != 0 && config.partial_fill_mode == 1;
  double capacity = 0.0;
  if (use_capacity) {
    const auto result = candle_capacity(
        std::isfinite(point.volume) ? std::optional<double>{point.volume}
                                    : std::nullopt,
        static_cast<CandleVolumeType>(point.volume_type),
        config.max_participation_rate);
    if (!result) {
      return NKB_STATUS_INVALID_VALUE;
    }
    capacity = *result;
  }
  const auto ratio = config.partial_fill_enabled == 0 ? 1.0
                     : config.partial_fill_mode == 0 ? config.partial_fill_ratio
                                                     : 1.0;
  return fill_quantity(requested, remaining, capacity, ratio, use_capacity,
                       quantity);
}

std::int32_t
apply_transaction_costs(const NkbBacktestRuntimeConfig &config,
                        RuntimeOrder &order, std::int32_t side, double quantity,
                        double price,
                        std::array<double, cost_component_count> &costs) {
  costs.fill(0.0);
  if (config.trade_costs_enabled == 0) {
    return NKB_STATUS_OK;
  }
  std::array<double, transaction_component_count> rates{};
  std::array<std::int32_t, transaction_component_count> methods{};
  std::array<std::int32_t, transaction_component_count> enabled{};
  std::array<std::int32_t, transaction_component_count> applies_to{};
  std::array<std::int32_t, transaction_component_count> already_charged{};
  std::array<double, transaction_component_count> transaction_costs{};
  std::array<std::int32_t, transaction_component_count> output_applies{};
  std::array<std::int32_t, transaction_component_count> newly_charged{};
  for (std::size_t index = 0; index < transaction_component_count; ++index) {
    rates[index] = config.trade_cost_rates[index];
    methods[index] = config.trade_cost_methods[index];
    enabled[index] = config.trade_cost_component_enabled[index];
    applies_to[index] = config.trade_cost_applies_to[index];
    already_charged[index] =
        order.charged[static_cast<std::size_t>(side)][index];
  }
  const auto status = backtest_transaction_costs(
      rates.data(), methods.data(), enabled.data(), applies_to.data(),
      already_charged.data(), transaction_component_count, side, quantity,
      config.quantity_multiplier, price, transaction_costs.data(),
      output_applies.data(), newly_charged.data());
  if (status != NKB_STATUS_OK) {
    return status;
  }
  std::copy(transaction_costs.begin(), transaction_costs.end(), costs.begin());
  for (std::size_t index = 0; index < transaction_component_count; ++index) {
    if (newly_charged[index] != 0) {
      order.charged[static_cast<std::size_t>(side)][index] = 1;
    }
  }
  return NKB_STATUS_OK;
}

std::int32_t
apply_holding_costs(const NkbBacktestRuntimeConfig &config, bool is_long,
                    double notional_days,
                    std::array<double, cost_component_count> &costs) {
  if (config.trade_costs_enabled == 0) {
    return NKB_STATUS_OK;
  }
  for (std::size_t index = transaction_component_count;
       index < cost_component_count; ++index) {
    const bool eligible = index != transaction_component_count || !is_long;
    const bool applies = eligible &&
                         config.trade_cost_component_enabled[index] != 0 &&
                         (config.trade_cost_applies_to[index] == 0 ||
                          (is_long ? config.trade_cost_applies_to[index] == 2
                                   : config.trade_cost_applies_to[index] == 1));
    if (!applies) {
      continue;
    }
    const double rates[]{config.trade_cost_rates[index]};
    const std::int32_t methods[]{3};
    const std::int32_t enabled[]{1};
    const std::int32_t charge_order[]{1};
    double value[1]{};
    const auto status = trade_costs(rates, methods, enabled, charge_order, 1,
                                    0.0, notional_days, value);
    if (status != NKB_STATUS_OK) {
      return status;
    }
    costs[index] += value[0];
    if (!std::isfinite(costs[index])) {
      return NKB_STATUS_OVERFLOW;
    }
  }
  return NKB_STATUS_OK;
}

std::int32_t add_entry_fill(const NkbBacktestRuntimeConfig &config,
                            const NkbBacktestInputCandle &candle,
                            const NkbIntrabarPoint &point, RuntimeOrder &order,
                            double fill_quantity, double reference_price,
                            std::int32_t price_source,
                            bool price_already_slipped,
                            std::vector<NkbBacktestRuntimeFill> &fills,
                            double &capital, std::uint32_t &random_state) {
  double execution_price = reference_price;
  if (config.slippage_enabled != 0 && !price_already_slipped) {
    const auto slippage_status = calculate_slippage(
        config, point, candle.candle, reference_price, fill_quantity, true,
        order.value.signal == 1, random_state, execution_price);
    if (slippage_status != NKB_STATUS_OK) {
      return slippage_status;
    }
  }
  const auto requested_quantity = order.value.remaining_entry_quantity;
  const auto accounting = record_entry_fill(NkbBacktestEntryFillInput{
      .previous_entry_price = order.value.entry_price,
      .previous_position_size = order.value.position_size,
      .previous_remaining_position_size = order.value.remaining_position_size,
      .remaining_entry_quantity = order.value.remaining_entry_quantity,
      .fill_quantity = fill_quantity,
      .fill_price = execution_price,
      .stop_loss = order.value.stop_loss,
      .pnl_multiplier = order.value.pnl_multiplier,
  });
  if (!accounting) {
    return NKB_STATUS_INVALID_VALUE;
  }
  std::array<double, cost_component_count> costs{};
  const auto cost_status = apply_transaction_costs(
      config, order, 0, fill_quantity, execution_price, costs);
  if (cost_status != NKB_STATUS_OK) {
    return cost_status;
  }
  order.value.entry_price = accounting->entry_price;
  order.value.position_size = accounting->position_size;
  order.value.risk_amount = accounting->risk_amount;
  order.value.remaining_entry_quantity = accounting->remaining_entry_quantity;
  order.value.remaining_position_size = accounting->remaining_position_size;
  std::array<double, cost_component_count> capital_adjustments{};
  std::transform(costs.begin(), costs.end(), capital_adjustments.begin(),
                 [](double cost) { return -cost; });
  auto adjustment_status = adjust_capital(capital, capital_adjustments.data(),
                                          capital_adjustments.size());
  if (adjustment_status != NKB_STATUS_OK) {
    return adjustment_status;
  }
  adjustment_status =
      adjust_capital(order.value.realized_profit_loss,
                     capital_adjustments.data(), capital_adjustments.size());
  if (adjustment_status != NKB_STATUS_OK) {
    return adjustment_status;
  }
  adjustment_status = update_cost_totals(order.value, costs);
  if (adjustment_status != NKB_STATUS_OK) {
    return adjustment_status;
  }
  order.entry_lots.push_back(NkbBacktestEntryLot{
      .quantity = fill_quantity,
      .price = execution_price,
      .timestamp = candle.timestamp_micros / 1'000'000,
  });
  NkbBacktestRuntimeFill fill{};
  fill.order_id = order.value.id;
  fill.kind = NKB_RUNTIME_FILL_ENTRY;
  fill.price_source = price_source;
  fill.phase = point.phase;
  fill.quantity = fill_quantity;
  fill.requested_quantity = requested_quantity;
  fill.remaining_quantity = accounting->remaining_entry_quantity;
  fill.fill_ratio = accounting->fill_ratio;
  fill.status = accounting->is_filled != 0 ? NKB_RUNTIME_FILL_STATUS_FILLED
                                           : NKB_RUNTIME_FILL_STATUS_PARTIAL;
  fill.price = execution_price;
  copy_timestamp(fill.timestamp, candle.timestamp);
  std::copy(costs.begin(), costs.end(), fill.trade_costs);
  fills.push_back(fill);
  ++order.value.fill_count;
  return std::isfinite(capital) ? NKB_STATUS_OK : NKB_STATUS_OVERFLOW;
}

std::int32_t add_exit_fill(const NkbBacktestRuntimeConfig &config,
                           const NkbBacktestInputCandle &candle,
                           const NkbIntrabarPoint &point, RuntimeOrder &order,
                           double fill_quantity, double reference_price,
                           std::int32_t price_source, std::int32_t reason,
                           std::vector<NkbBacktestRuntimeFill> &fills,
                           double &capital, std::uint32_t &random_state) {
  double execution_price = reference_price;
  if (config.slippage_enabled != 0) {
    const auto slippage_status = calculate_slippage(
        config, point, candle.candle, reference_price, fill_quantity, false,
        order.value.signal != 1, random_state, execution_price);
    if (slippage_status != NKB_STATUS_OK) {
      return slippage_status;
    }
  }
  std::array<double, cost_component_count> costs{};
  auto cost_status = apply_transaction_costs(config, order, 1, fill_quantity,
                                             execution_price, costs);
  if (cost_status != NKB_STATUS_OK) {
    return cost_status;
  }

  double notional_days = 0.0;
  if (config.trade_costs_enabled != 0) {
    const auto holding = consume_entry_notional_days(
        order.entry_lots,
        std::min(fill_quantity, order.value.remaining_position_size),
        candle.timestamp_micros / 1'000'000);
    if (!holding) {
      return NKB_STATUS_INVALID_VALUE;
    }
    notional_days = holding->notional_days;
    order.entry_lots = holding->remaining_entry_lots;
    cost_status = apply_holding_costs(config, order.value.signal == 1,
                                      notional_days, costs);
    if (cost_status != NKB_STATUS_OK) {
      return cost_status;
    }
  }

  const auto requested_quantity = order.value.remaining_position_size;
  const auto accounting = record_exit_fill(
      NkbBacktestExitFillInput{
          .entry_price = order.value.entry_price,
          .exit_price = execution_price,
          .quantity = fill_quantity,
          .pnl_multiplier = order.value.pnl_multiplier,
          .is_long = order.value.signal == 1 ? 1 : 0,
          .remaining_position_size = order.value.remaining_position_size,
          .closed_position_size = order.value.closed_position_size,
          .has_close_price = 0,
          .close_price = 0.0,
          .realized_profit_loss = order.value.realized_profit_loss,
          .gross_realized_profit_loss = order.value.gross_realized_profit_loss,
      },
      costs.data(), costs.size());
  if (!accounting) {
    return NKB_STATUS_INVALID_VALUE;
  }

  order.value.gross_realized_profit_loss =
      accounting->gross_realized_profit_loss;
  order.value.realized_profit_loss = accounting->realized_profit_loss;
  order.value.remaining_position_size = accounting->remaining_position_size;
  order.value.closed_position_size = accounting->closed_position_size;
  order.value.close_price = accounting->close_price;
  const auto totals_status = update_cost_totals(order.value, costs);
  if (totals_status != NKB_STATUS_OK) {
    return totals_status;
  }
  const auto capital_status =
      adjust_capital(capital, &accounting->net_profit_loss, 1);
  if (capital_status != NKB_STATUS_OK) {
    return capital_status;
  }

  NkbBacktestRuntimeFill fill{};
  fill.order_id = order.value.id;
  fill.kind = NKB_RUNTIME_FILL_EXIT;
  fill.price_source = price_source;
  fill.phase = point.phase;
  fill.reason = reason;
  fill.quantity = fill_quantity;
  fill.requested_quantity = requested_quantity;
  fill.remaining_quantity = accounting->remaining_position_size;
  fill.fill_ratio = accounting->fill_ratio;
  fill.status = accounting->is_filled != 0 ? NKB_RUNTIME_FILL_STATUS_FILLED
                                           : NKB_RUNTIME_FILL_STATUS_PARTIAL;
  fill.price = execution_price;
  fill.gross_profit_loss = accounting->gross_profit_loss;
  fill.net_profit_loss = accounting->net_profit_loss;
  fill.capital_after = capital;
  copy_timestamp(fill.timestamp, candle.timestamp);
  std::copy(costs.begin(), costs.end(), fill.trade_costs);
  fills.push_back(fill);
  ++order.value.fill_count;
  return std::isfinite(capital) ? NKB_STATUS_OK : NKB_STATUS_OVERFLOW;
}

std::int32_t make_entry_order(const NkbBacktestRuntimeConfig &config,
                              const NkbBacktestInputCandle &candle,
                              const NkbIntrabarPoint &point,
                              const NkbStrategyDecision &decision,
                              double capital, std::uint64_t id,
                              RuntimeOrder &order, double &fill_quantity,
                              std::int32_t &price_source, double &fill_price,
                              std::uint32_t &random_state) {
  const bool is_long = decision.signal == 1;
  const auto quote = is_long ? point.ask : point.bid;
  const auto entry_price = point_side_price(point, is_long);
  if (!std::isfinite(entry_price) || entry_price <= 0.0 ||
      decision.has_stop_loss == 0 || decision.has_take_profit == 0 ||
      decision.has_quantity == 0) {
    return NKB_STATUS_INVALID_VALUE;
  }
  const auto prepared = prepare_entry(NkbBacktestEntryInput{
      .strategy_quantity =
          static_cast<double>(decision.quantity) / strategy_scale,
      .quantity_step = config.quantity_step,
      .minimum_quantity = config.minimum_quantity,
      .position_multiplier = config.quantity_multiplier,
      .pnl_per_price_unit = config.pnl_per_price_unit,
      .requested_entry_price = entry_price,
      .stop_loss = static_cast<double>(decision.stop_loss) / strategy_scale,
  });
  if (!prepared) {
    return NKB_STATUS_INVALID_VALUE;
  }
  if (prepared->rejection_reason != 0) {
    return NKB_STATUS_UNSUPPORTED_VALUE;
  }
  order = {};
  order.value.id = id;
  order.value.signal = decision.signal;
  order.value.entry_price = entry_price;
  order.value.stop_loss =
      static_cast<double>(decision.stop_loss) / strategy_scale;
  order.value.take_profit =
      static_cast<double>(decision.take_profit) / strategy_scale;
  order.value.strategy_quantity = prepared->strategy_quantity;
  order.value.quantity_multiplier = config.quantity_multiplier;
  order.value.pnl_multiplier = prepared->pnl_multiplier;
  order.value.requested_position_size = prepared->requested_position_size;
  order.value.remaining_entry_quantity = prepared->requested_position_size;
  order.value.requested_risk_amount = prepared->requested_risk_amount;
  order.value.capital_at_open = capital;
  order.value.first_fill_index = 0;
  copy_timestamp(order.value.open_timestamp, candle.timestamp);
  price_source = execution_price_source(point.phase, is_long, quote);
  auto margin_price = entry_price;
  const auto fill_status = fill_quantity_for_event(
      prepared->requested_position_size, prepared->requested_position_size,
      config, point, fill_quantity);
  if (fill_status != NKB_STATUS_OK) {
    return fill_status;
  }
  fill_price = entry_price;
  if (fill_quantity > quantity_epsilon) {
    const auto slippage_status = calculate_slippage(
        config, point, candle.candle, entry_price, fill_quantity, true, is_long,
        random_state, fill_price);
    if (slippage_status != NKB_STATUS_OK) {
      return slippage_status;
    }
    margin_price = fill_price;
  }
  const auto margin =
      config.initial_margin_rate > 0.0
          ? check_initial_margin(NkbBacktestMarginInput{
                .position_size = prepared->requested_position_size,
                .entry_price = margin_price,
                .initial_margin_rate = config.initial_margin_rate,
                .available_capital = capital,
            })
          : std::expected<NkbBacktestMarginResult, MarginCheckError>{
                NkbBacktestMarginResult{1, 0.0}};
  if (!margin) {
    return NKB_STATUS_INVALID_VALUE;
  }
  order.value.requested_initial_margin = margin->required_initial_margin;
  if (margin->has_sufficient_capital == 0) {
    return NKB_STATUS_INSUFFICIENT_MARGIN;
  }
  return NKB_STATUS_OK;
}

} // namespace

std::int32_t run_backtest(
    const NkbBacktestInputCandle *candles, uint64_t candle_count,
    const NkbBacktestRuntimeConfig *config,
    const NkbBacktestCashFlow *cash_flows, uint64_t cash_flow_count,
    NkbStrategyState *strategy_state, NkbBacktestRuntimeDecision *decisions,
    uint64_t decision_capacity, NkbBacktestRuntimeOrder *orders,
    uint64_t order_capacity, NkbBacktestRuntimeFill *fills,
    uint64_t fill_capacity, NkbBacktestRuntimeCashFlow *cash_flow_events,
    uint64_t cash_flow_event_capacity, NkbBacktestRuntimeResult *output) {
  if (config == nullptr || strategy_state == nullptr || output == nullptr ||
      (candle_count > 0 && (candles == nullptr || decisions == nullptr ||
                            orders == nullptr || fills == nullptr)) ||
      (cash_flow_count > 0 && cash_flows == nullptr)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  if (candle_count >
          std::numeric_limits<std::uint64_t>::max() / event_count_per_candle ||
      candle_count > std::numeric_limits<std::size_t>::max() ||
      cash_flow_count > std::numeric_limits<std::size_t>::max()) {
    return NKB_STATUS_OVERFLOW;
  }
  const auto event_capacity = candle_count * event_count_per_candle;
  if (config->partial_fill_enabled != 0 &&
      event_capacity > std::numeric_limits<std::uint64_t>::max() / 2) {
    return NKB_STATUS_OVERFLOW;
  }
  const auto fill_capacity_required =
      config->partial_fill_enabled != 0 ? event_capacity * 2 : candle_count * 2;
  if (decision_capacity < event_capacity || order_capacity < candle_count ||
      fill_capacity < fill_capacity_required ||
      (cash_flow_count > 0 && (cash_flow_events == nullptr ||
                               cash_flow_event_capacity < cash_flow_count))) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  if (!valid_config(*config)) {
    return NKB_STATUS_INVALID_VALUE;
  }

  try {
    int64_t previous_timestamp = std::numeric_limits<int64_t>::min();
    for (uint64_t index = 0; index < candle_count; ++index) {
      if (std::memchr(candles[index].timestamp, '\0',
                      sizeof(candles[index].timestamp)) == nullptr ||
          (index > 0 && candles[index].timestamp_micros < previous_timestamp)) {
        return NKB_STATUS_INVALID_ARGUMENT;
      }
      int year = 0;
      unsigned month = 0;
      unsigned day = 0;
      int minute = 0;
      if (!timestamp_parts(candles[index].timestamp, year, month, day,
                           minute)) {
        return NKB_STATUS_INVALID_VALUE;
      }
      previous_timestamp = candles[index].timestamp_micros;
    }
    for (uint64_t index = 0; index < cash_flow_count; ++index) {
      const auto &flow = cash_flows[index];
      if (!valid_flag(flow.has_ex_date) ||
          !std::isfinite(flow.amount_per_unit)) {
        return NKB_STATUS_INVALID_VALUE;
      }
    }

    std::vector<std::uint8_t> cash_flow_processed(
        static_cast<std::size_t>(cash_flow_count), 0);
    std::vector<uint64_t> cash_flow_order(
        static_cast<std::size_t>(cash_flow_count));
    std::iota(cash_flow_order.begin(), cash_flow_order.end(), 0);
    std::stable_sort(cash_flow_order.begin(), cash_flow_order.end(),
                     [cash_flows](uint64_t left, uint64_t right) {
                       return cash_flows[left].available_timestamp_micros <
                              cash_flows[right].available_timestamp_micros;
                     });
    std::vector<uint64_t> available_cash_flows;
    available_cash_flows.reserve(static_cast<std::size_t>(cash_flow_count));
    uint64_t cash_flow_cursor = 0;

    std::vector<RuntimeOrder> runtime_orders;
    runtime_orders.reserve(static_cast<std::size_t>(
        std::min<std::uint64_t>(event_capacity, 4096)));
    std::vector<NkbBacktestRuntimeFill> runtime_fills;
    runtime_fills.reserve(static_cast<std::size_t>(
        std::min<std::uint64_t>(event_capacity * 2, 8192)));
    std::vector<NkbBacktestRuntimeCashFlow> runtime_cash_flows;
    runtime_cash_flows.reserve(static_cast<std::size_t>(cash_flow_count));

    double capital = config->initial_capital;
    double total_cash_flow_amount = 0.0;
    std::uint64_t processed_events = 0;
    std::int64_t open_order_index = -1;
    std::uint32_t random_state =
        config->random_seed == 0 ? 0x9e3779b9u : config->random_seed;
    for (uint64_t candle_index = 0; candle_index < candle_count;
         ++candle_index) {
      const auto &input_candle = candles[candle_index];
      NkbIntrabarPoint points[event_count_per_candle]{};
      const auto intrabar_status = build_intrabar(
          &input_candle.candle, 1, points, event_count_per_candle);
      if (intrabar_status != NKB_STATUS_OK) {
        return intrabar_status;
      }
      for (uint64_t phase_index = 0; phase_index < event_count_per_candle;
           ++phase_index) {
        const auto &point = points[phase_index];
        NkbStrategyDecision strategy_decision{};
        const auto has_previous = candle_index > 0 ? 1 : 0;
        const auto *previous =
            has_previous != 0 ? &candles[candle_index - 1].candle : nullptr;
        const auto strategy_status = nkb_strategy_step(
            strategy_state, point.phase, input_candle.timestamp, point.mid,
            point.bid, point.ask, has_previous,
            previous == nullptr ? 0.0 : previous->low,
            previous == nullptr ? 0.0 : previous->high,
            previous == nullptr ? 0.0 : previous->bid_low,
            previous == nullptr ? 0.0 : previous->ask_high, nullptr, 0,
            config->initial_capital, config->pnl_per_price_unit,
            &strategy_decision);
        if (strategy_status != NKB_STATUS_OK) {
          return strategy_status;
        }

        auto &event_result = decisions[processed_events];
        event_result = {};
        copy_timestamp(event_result.timestamp, input_candle.timestamp);
        event_result.phase = point.phase;
        const auto active_event = event_is_active(input_candle, *config);
        event_result.is_active = active_event ? 1 : 0;
        event_result.mid = point.mid;
        event_result.source_high = point.source_high;
        event_result.source_low = point.source_low;
        event_result.bid = point.bid;
        event_result.ask = point.ask;
        event_result.volume = point.volume;
        event_result.volume_type = point.volume_type;
        event_result.signal = strategy_decision.signal;
        event_result.has_stop_loss = strategy_decision.has_stop_loss;
        event_result.stop_loss =
            static_cast<double>(strategy_decision.stop_loss) / strategy_scale;
        event_result.has_take_profit = strategy_decision.has_take_profit;
        event_result.take_profit =
            static_cast<double>(strategy_decision.take_profit) / strategy_scale;
        event_result.has_quantity = strategy_decision.has_quantity;
        event_result.quantity =
            static_cast<double>(strategy_decision.quantity) / strategy_scale;

        while (cash_flow_cursor < cash_flow_count &&
               cash_flows[cash_flow_order[cash_flow_cursor]]
                       .available_timestamp_micros <=
                   input_candle.timestamp_micros) {
          available_cash_flows.push_back(cash_flow_order[cash_flow_cursor++]);
        }
        if (config->cash_flows_enabled != 0 &&
            input_candle.timestamp_micros >= config->from_timestamp_micros) {
          for (const auto flow_index : available_cash_flows) {
            if (cash_flow_processed[flow_index] != 0) {
              continue;
            }
            const auto &flow = cash_flows[flow_index];
            const bool has_open_position =
                open_order_index >= 0 &&
                runtime_orders[static_cast<std::size_t>(open_order_index)]
                        .value.remaining_position_size > quantity_epsilon;
            NkbBacktestCashFlowEligibilityResult eligibility{};
            const auto cash_status = evaluate_cash_flow(
                NkbBacktestCashFlowEligibilityInput{
                    .include_cash_flows = 1,
                    .event_type = flow.event_type,
                    .has_ex_date = flow.has_ex_date,
                    .ex_date_timestamp_micros = flow.ex_date_timestamp_micros,
                    .available_timestamp_micros =
                        flow.available_timestamp_micros,
                    .candle_timestamp_micros = input_candle.timestamp_micros,
                    .status = flow.status,
                    .already_processed = 0,
                    .has_open_position = has_open_position ? 1 : 0,
                    .amount_per_unit = flow.amount_per_unit,
                    .quantity = has_open_position
                                    ? runtime_orders[static_cast<std::size_t>(
                                                         open_order_index)]
                                          .value.remaining_position_size
                                    : 0.0,
                    .is_long = !has_open_position ||
                                       runtime_orders[static_cast<std::size_t>(
                                                          open_order_index)]
                                               .value.signal == 1
                                   ? 1
                                   : 0,
                },
                eligibility);
            if (cash_status != NKB_STATUS_OK) {
              return cash_status;
            }
            if (eligibility.is_eligible == 0) {
              continue;
            }
            cash_flow_processed[flow_index] = 1;
            if (!has_open_position) {
              continue;
            }
            const auto order_id =
                runtime_orders[static_cast<std::size_t>(open_order_index)]
                    .value.id;
            const auto capital_status =
                adjust_capital(capital, &eligibility.amount, 1);
            if (capital_status != NKB_STATUS_OK) {
              return capital_status;
            }
            total_cash_flow_amount += eligibility.amount;
            if (!std::isfinite(total_cash_flow_amount)) {
              return NKB_STATUS_OVERFLOW;
            }
            NkbBacktestRuntimeCashFlow cash_flow_event{};
            cash_flow_event.event_id = flow.id;
            cash_flow_event.event_type = flow.event_type;
            cash_flow_event.status = flow.status;
            cash_flow_event.ex_date_timestamp_micros =
                flow.ex_date_timestamp_micros;
            cash_flow_event.available_timestamp_micros =
                flow.available_timestamp_micros;
            cash_flow_event.order_id = order_id;
            cash_flow_event.timestamp_micros = input_candle.timestamp_micros;
            cash_flow_event.quantity =
                runtime_orders[static_cast<std::size_t>(open_order_index)]
                    .value.remaining_position_size;
            cash_flow_event.amount_per_unit = flow.amount_per_unit;
            cash_flow_event.amount = eligibility.amount;
            runtime_cash_flows.push_back(cash_flow_event);
          }
        }

        if (input_candle.timestamp_micros < config->from_timestamp_micros) {
          ++processed_events;
          continue;
        }

        double remaining_capacity = 0.0;
        const bool has_capacity =
            config->partial_fill_enabled != 0 && config->partial_fill_mode == 1;
        if (has_capacity) {
          const auto capacity = candle_capacity(
              std::isfinite(point.volume) ? std::optional<double>{point.volume}
                                          : std::nullopt,
              static_cast<CandleVolumeType>(point.volume_type),
              config->max_participation_rate);
          if (!capacity) {
            return NKB_STATUS_INVALID_VALUE;
          }
          remaining_capacity = *capacity;
        }

        const auto had_open_order = open_order_index >= 0;
        if (open_order_index >= 0) {
          auto &order =
              runtime_orders[static_cast<std::size_t>(open_order_index)];
          const bool exit_was_pending = order.pending_exit_reason != 0;
          if (order.value.remaining_entry_quantity > quantity_epsilon &&
              config->partial_fill_enabled != 0 &&
              (config->partial_fill_mode == 1 ||
               point.phase == NKB_PHASE_OPEN)) {
            double entry_quantity = 0.0;
            auto status =
                fill_quantity_for_event(order.value.requested_position_size,
                                        order.value.remaining_entry_quantity,
                                        *config, point, entry_quantity);
            if (status != NKB_STATUS_OK) {
              return status;
            }
            if (has_capacity) {
              entry_quantity = std::min(entry_quantity, remaining_capacity);
              remaining_capacity -= entry_quantity;
            }
            if (entry_quantity > quantity_epsilon) {
              const bool is_long = order.value.signal == 1;
              const auto reference = point_side_price(point, is_long);
              status = add_entry_fill(
                  *config, input_candle, point, order, entry_quantity,
                  reference,
                  execution_price_source(point.phase, is_long,
                                         is_long ? point.ask : point.bid),
                  false, runtime_fills, capital, random_state);
              if (status != NKB_STATUS_OK) {
                return status;
              }
            }
          }
          if (point.phase == NKB_PHASE_CLOSE &&
              order.value.remaining_entry_quantity > quantity_epsilon &&
              config->partial_fill_enabled != 0 &&
              config->unfilled_order_policy == 1) {
            order.value.cancelled_entry_quantity +=
                order.value.remaining_entry_quantity;
            order.value.remaining_entry_quantity = 0.0;
          }

          const bool is_long = order.value.signal == 1;
          const auto observed_quote = is_long ? point.bid : point.ask;
          const bool has_observed_price = std::isfinite(observed_quote) ||
                                          std::isfinite(point.mid);
          const auto observed_price =
              std::isfinite(observed_quote) ? observed_quote : point.mid;
          const auto observed_price_source = execution_price_source(
              point.phase, !is_long, observed_quote);
          const NkbBacktestExcursionInput excursion_input{
              .is_long = is_long ? 1 : 0,
              .bid_low = input_candle.candle.bid_low,
              .bid_high = input_candle.candle.bid_high,
              .ask_low = input_candle.candle.ask_low,
              .ask_high = input_candle.candle.ask_high,
              .low = input_candle.candle.low,
              .high = input_candle.candle.high,
              .has_adverse_extreme = order.has_adverse_extreme ? 1 : 0,
              .adverse_extreme = order.adverse_extreme,
              .has_favorable_extreme = order.has_favorable_extreme ? 1 : 0,
              .favorable_extreme = order.favorable_extreme,
              .has_observed_price = has_observed_price ? 1 : 0,
              .observed_price = observed_price,
              .stop_loss = order.value.stop_loss,
              .take_profit = order.value.take_profit,
              .has_stop_loss_distance =
                  order.has_stop_loss_distance ? 1 : 0,
              .stop_loss_distance = order.stop_loss_distance,
              .has_take_profit_distance =
                  order.has_take_profit_distance ? 1 : 0,
              .take_profit_distance = order.take_profit_distance,
          };
          NkbBacktestExcursionResult excursion{};
          const auto excursion_status =
              update_excursion_extremes(excursion_input, excursion);
          if (excursion_status != NKB_STATUS_OK) {
            return excursion_status;
          }
          event_result.observation_order_id = order.value.id;
          event_result.has_observed_price = has_observed_price ? 1 : 0;
          event_result.observed_price = observed_price;
          event_result.observed_price_source = observed_price_source;
          if (excursion.update_adverse != 0) {
            order.has_adverse_extreme = true;
            order.adverse_extreme = excursion.adverse_price;
            event_result.update_adverse = 1;
            event_result.adverse_price = excursion.adverse_price;
            event_result.adverse_source = excursion.adverse_source;
          }
          if (excursion.update_favorable != 0) {
            order.has_favorable_extreme = true;
            order.favorable_extreme = excursion.favorable_price;
            event_result.update_favorable = 1;
            event_result.favorable_price = excursion.favorable_price;
            event_result.favorable_source = excursion.favorable_source;
          }
          if (excursion.update_stop_loss != 0) {
            order.has_stop_loss_distance = true;
            order.stop_loss_distance = excursion.stop_loss_distance;
            order.closest_stop_loss_price = observed_price;
            order.closest_stop_loss_source = observed_price_source;
            event_result.update_stop_loss_distance = 1;
            event_result.stop_loss_distance = excursion.stop_loss_distance;
          }
          if (excursion.update_take_profit != 0) {
            order.has_take_profit_distance = true;
            order.take_profit_distance = excursion.take_profit_distance;
            order.closest_take_profit_price = observed_price;
            order.closest_take_profit_source = observed_price_source;
            event_result.update_take_profit_distance = 1;
            event_result.take_profit_distance =
                excursion.take_profit_distance;
          }

          NkbBacktestExitInput exit_input{
              .phase = point.phase,
              .mid = point.mid,
              .bid = point.bid,
              .ask = point.ask,
              .signal = order.value.signal,
              .stop_loss = order.value.stop_loss,
              .take_profit = order.value.take_profit,
              .requested_reason = order.pending_exit_reason,
          };
          NkbBacktestExitResult exit{};
          const auto status = resolve_order_exit(
              exit_input,
              order.value.remaining_position_size > quantity_epsilon ? 1 : 0,
              0);
          if (!status) {
            return status_from_execution_error(status.error());
          }
          exit = *status;
          if (exit.reason != 0) {
            order.value.cancelled_entry_quantity +=
                order.value.remaining_entry_quantity;
            order.value.remaining_entry_quantity = 0.0;
            if (order.pending_exit_reason == 0) {
              order.pending_exit_reason = exit.reason;
              order.pending_exit_quantity = order.value.remaining_position_size;
            }
            const bool can_retry = config->partial_fill_enabled == 0 ||
                                   config->partial_fill_mode == 1 ||
                                   !exit_was_pending ||
                                   point.phase == NKB_PHASE_OPEN;
            double exit_quantity = 0.0;
            if (can_retry) {
              auto fill_status =
                  fill_quantity_for_event(order.pending_exit_quantity,
                                          order.value.remaining_position_size,
                                          *config, point, exit_quantity);
              if (fill_status != NKB_STATUS_OK) {
                return fill_status;
              }
              if (has_capacity) {
                exit_quantity = std::min(exit_quantity, remaining_capacity);
                remaining_capacity -= exit_quantity;
              }
            }
            if (exit_quantity > quantity_epsilon) {
              const auto fill_status = add_exit_fill(
                  *config, input_candle, point, order, exit_quantity,
                  exit.price, exit.price_source, exit.reason, runtime_fills,
                  capital, random_state);
              if (fill_status != NKB_STATUS_OK) {
                return fill_status;
              }
            }
            if (order.value.remaining_position_size <= quantity_epsilon) {
              order.value.remaining_position_size = 0.0;
              order.value.is_closed = 1;
              order.value.close_reason = order.pending_exit_reason;
              order.value.capital_after_close = capital;
              copy_timestamp(order.value.close_timestamp,
                             input_candle.timestamp);
              order.value.profit_loss = order.value.realized_profit_loss;
              open_order_index = -1;
            } else if (config->unfilled_order_policy == 1) {
              order.value.cancelled_exit_quantity +=
                  order.value.remaining_position_size;
              order.pending_exit_reason = 0;
              order.pending_exit_quantity = 0.0;
            }
          }
        }

        if (active_event && !had_open_order && open_order_index < 0 &&
            (strategy_decision.signal == 1 || strategy_decision.signal == 2)) {
          RuntimeOrder order{};
          double entry_quantity = 0.0;
          double entry_fill_price = 0.0;
          std::int32_t source = 0;
          const auto status = make_entry_order(
              *config, input_candle, point, strategy_decision, capital,
              runtime_orders.size() + 1, order, entry_quantity, source,
              entry_fill_price, random_state);
          if (status == NKB_STATUS_UNSUPPORTED_VALUE ||
              status == NKB_STATUS_INSUFFICIENT_MARGIN) {
            event_result.entry_status = NKB_RUNTIME_ENTRY_REJECTED;
            event_result.rejection_reason =
                status == NKB_STATUS_INSUFFICIENT_MARGIN
                    ? NKB_RUNTIME_REJECTION_INSUFFICIENT_MARGIN
                    : NKB_RUNTIME_REJECTION_MINIMUM_QUANTITY;
          } else if (status != NKB_STATUS_OK) {
            return status;
          } else {
            runtime_orders.push_back(std::move(order));
            open_order_index =
                static_cast<std::int64_t>(runtime_orders.size() - 1);
            auto &created =
                runtime_orders[static_cast<std::size_t>(open_order_index)];
            created.value.first_fill_index = runtime_fills.size();
            created.value.entry_price_source = source;
            created.value.entry_decision_index = processed_events;
            if (entry_quantity > quantity_epsilon) {
              const auto fill_status =
                  add_entry_fill(*config, input_candle, point, created,
                                 entry_quantity, entry_fill_price, source, true,
                                 runtime_fills, capital, random_state);
              if (fill_status != NKB_STATUS_OK) {
                return fill_status;
              }
              if (has_capacity) {
                remaining_capacity =
                    std::max(0.0, remaining_capacity - entry_quantity);
              }
            }
            if (created.value.remaining_entry_quantity <= quantity_epsilon) {
              event_result.entry_status = NKB_RUNTIME_ENTRY_FILLED;
            } else {
              event_result.entry_status = NKB_RUNTIME_ENTRY_PARTIAL;
              if (point.phase == NKB_PHASE_CLOSE &&
                  config->partial_fill_enabled != 0 &&
                  config->unfilled_order_policy == 1) {
                created.value.cancelled_entry_quantity +=
                    created.value.remaining_entry_quantity;
                created.value.remaining_entry_quantity = 0.0;
              }
            }
          }
        }
        ++processed_events;
      }
    }

    NkbBacktestRuntimeResult result{};
    result.initial_capital = config->initial_capital;
    result.ending_capital = capital;
    result.total_cash_flows = total_cash_flow_amount;
    result.processed_event_count = processed_events;
    result.order_count = runtime_orders.size();
    result.fill_count = runtime_fills.size();
    result.cash_flow_count = runtime_cash_flows.size();
    for (const auto &order : runtime_orders) {
      result.gross_realized_profit_loss +=
          order.value.gross_realized_profit_loss;
      result.realized_profit_loss += order.value.realized_profit_loss;
      result.total_trade_costs +=
          std::accumulate(std::begin(order.value.trade_cost_totals),
                          std::end(order.value.trade_cost_totals), 0.0);
      auto &entry_decision = decisions[order.value.entry_decision_index];
      const auto filled_entry_quantity =
          std::max(0.0, order.value.requested_position_size -
                            order.value.remaining_entry_quantity -
                            order.value.cancelled_entry_quantity);
      if (order.value.remaining_entry_quantity > quantity_epsilon) {
        entry_decision.entry_status =
            filled_entry_quantity > 0.0 ? NKB_RUNTIME_ENTRY_PARTIAL
                                        : NKB_RUNTIME_ENTRY_PENDING;
      } else if (order.value.cancelled_entry_quantity > quantity_epsilon) {
        entry_decision.entry_status =
            filled_entry_quantity > 0.0 ? NKB_RUNTIME_ENTRY_PARTIAL
                                        : NKB_RUNTIME_ENTRY_CANCELLED;
      } else {
        entry_decision.entry_status = NKB_RUNTIME_ENTRY_FILLED;
      }
    }
    if (!std::isfinite(result.gross_realized_profit_loss) ||
        !std::isfinite(result.realized_profit_loss) ||
        !std::isfinite(result.total_trade_costs)) {
      return NKB_STATUS_OVERFLOW;
    }
    for (std::size_t index = 0; index < runtime_orders.size(); ++index) {
      runtime_orders[index].value.pending_exit_reason =
          runtime_orders[index].pending_exit_reason;
      runtime_orders[index].value.pending_exit_quantity =
          runtime_orders[index].pending_exit_quantity;
      orders[index] = runtime_orders[index].value;
    }
    std::copy(runtime_fills.begin(), runtime_fills.end(), fills);
    std::copy(runtime_cash_flows.begin(), runtime_cash_flows.end(),
              cash_flow_events);
    *output = result;
    return NKB_STATUS_OK;
  } catch (...) {
    return NKB_STATUS_INTERNAL_ERROR;
  }
}

} // namespace nikaido::backtest
