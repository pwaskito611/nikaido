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

// === Constants =============================================================

// Step 1: Compile-time constants that define per-candle event layout and
//         cost component counts.
constexpr std::uint64_t event_count_per_candle = 7;
constexpr std::size_t cost_component_count = 7;
constexpr std::size_t transaction_component_count = 5;
constexpr double quantity_epsilon = 1e-12;
constexpr double strategy_scale = 100'000'000.0;
constexpr std::size_t timestamp_capacity = 32;

// === Runtime order state ===================================================

// Step 1: Internal per-order state that carries both the ABI view (`value`)
//         and bookkeeping that is not exposed to the caller.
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

// === Error translation =====================================================

std::int32_t status_from_execution_error(OrderExecutionError error) {
  // Step 1: Map order-execution errors to the ABI status codes.
  return error == OrderExecutionError::invalid_argument
             ? NKB_STATUS_INVALID_ARGUMENT
             : NKB_STATUS_INVALID_VALUE;
}

std::int32_t status_from_dynamic_slippage_error(DynamicSlippageError error) {
  // Step 1: Map each dynamic-slippage error to its ABI status code.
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
  // Step 2: Fall back to internal-error for unknown values.
  return NKB_STATUS_INTERNAL_ERROR;
}

// === Configuration validation ==============================================

bool valid_flag(std::int32_t value) {
  // Step 1: A boolean flag must be exactly 0 or 1.
  return value == 0 || value == 1;
}

bool valid_slippage_config(const NkbBacktestRuntimeConfig &config) {
  // Step 1: Reject out-of-range enums, non-finite numerics, and broken ranges.
  if (!valid_flag(config.slippage_enabled) || config.slippage_mode < 0 ||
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
      !std::isfinite(config.spread_factor) || config.spread_factor < 0.0) {
    return false;
  }
  // Step 2: In random mode, the mean must lie within the configured range.
  if (config.slippage_mode == 2 &&
      (config.slippage_mean < config.minimum_slippage ||
       config.slippage_mean > config.maximum_slippage)) {
    return false;
  }
  // Step 3: Configuration is valid.
  return true;
}

bool valid_trade_cost_config(const NkbBacktestRuntimeConfig &config) {
  // Step 1: Validate every trade-cost component.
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
  // Step 2: Configuration is valid.
  return true;
}

bool valid_strategy_context_config(const NkbBacktestRuntimeConfig &config) {
  // Step 1: Non-empty strategy slices must have a backing pointer.
  if ((config.strategy_related_pair_count > 0 &&
       config.strategy_related_pairs == nullptr) ||
      (config.strategy_fundamental_observation_count > 0 &&
       config.strategy_fundamental_observations == nullptr) ||
      (config.strategy_news_item_count > 0 &&
       config.strategy_news_items == nullptr) ||
      (config.strategy_cash_flow_count > 0 &&
       config.strategy_cash_flows == nullptr)) {
    return false;
  }
  // Step 2: Enforce sane upper bounds on each slice length.
  return config.strategy_related_pair_count <= 100'000 &&
         config.strategy_fundamental_observation_count <= 1'000'000 &&
         config.strategy_news_item_count <= 1'000'000 &&
         config.strategy_cash_flow_count <= 1'000'000;
}

bool valid_config(const NkbBacktestRuntimeConfig &config) {
  // Step 1: Validate the top-level scalar fields.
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
      !valid_flag(config.trade_costs_enabled) ||
      !valid_flag(config.cash_flows_enabled)) {
    return false;
  }
  // Step 2: Validate the sub-configurations.
  return valid_slippage_config(config) && valid_trade_cost_config(config) &&
         valid_strategy_context_config(config);
}

// === Capital accounting ====================================================

std::int32_t adjust_capital(double &capital, const double *adjustments,
                            std::uint64_t count) {
  // Step 1: Apply the adjustments and capture the updated capital.
  double updated = 0.0;
  const auto status =
      apply_capital_adjustments(capital, adjustments, count, updated);
  // Step 2: Commit the updated capital only on success.
  if (status == NKB_STATUS_OK) {
    capital = updated;
  }
  return status;
}

// === Cost totals ===========================================================

std::int32_t
update_cost_totals(NkbBacktestRuntimeOrder &order,
                   const std::array<double, cost_component_count> &costs) {
  // Step 1: Accumulate the new costs into the running totals.
  std::array<double, cost_component_count> updated{};
  const auto status = accumulate_trade_cost_totals(
      order.trade_cost_totals, costs.data(), costs.size(), updated.data());
  // Step 2: Commit the updated totals on success.
  if (status == NKB_STATUS_OK) {
    std::copy(updated.begin(), updated.end(), order.trade_cost_totals);
  }
  return status;
}

// === Order state ===========================================================

std::int32_t compute_entry_status(bool entry_pending, bool entry_partial,
                                  bool entry_cancelled) {
  // Step 1: Pending entry maps to pending or partial.
  if (entry_pending) {
    return entry_partial ? NKB_RUNTIME_ENTRY_PARTIAL
                         : NKB_RUNTIME_ENTRY_PENDING;
  }
  // Step 2: Cancelled entry maps to cancelled or partial.
  if (entry_cancelled) {
    return entry_partial ? NKB_RUNTIME_ENTRY_PARTIAL
                         : NKB_RUNTIME_ENTRY_CANCELLED;
  }
  // Step 3: Otherwise the entry is considered fully filled.
  return NKB_RUNTIME_ENTRY_FILLED;
}

std::int32_t compute_exit_status(bool position_closed, bool exit_pending,
                                 bool exit_partial, bool exit_cancelled) {
  // Step 1: A closed position maps to filled.
  if (position_closed) {
    return NKB_STRATEGY_EXIT_FILLED;
  }
  // Step 2: Pending exit maps to pending or partial.
  if (exit_pending) {
    return exit_partial ? NKB_STRATEGY_EXIT_PARTIALLY_FILLED
                        : NKB_STRATEGY_EXIT_PENDING;
  }
  // Step 3: Cancelled exit maps to cancelled or partial.
  if (exit_cancelled) {
    return exit_partial ? NKB_STRATEGY_EXIT_PARTIALLY_FILLED
                        : NKB_STRATEGY_EXIT_CANCELLED;
  }
  // Step 4: Otherwise the exit was not requested (or is partial).
  return exit_partial ? NKB_STRATEGY_EXIT_PARTIALLY_FILLED
                      : NKB_STRATEGY_EXIT_NOT_REQUESTED;
}

NkbStrategyActiveOrder strategy_active_order(const RuntimeOrder &order) {
  // Step 1: Derive the entry/exit fill quantities from the order view.
  const auto &value = order.value;
  const auto filled_entry = std::max(
      0.0, value.requested_position_size - value.remaining_entry_quantity -
               value.cancelled_entry_quantity);
  const bool entry_pending = value.remaining_entry_quantity > quantity_epsilon;
  const bool entry_partial = filled_entry > quantity_epsilon;
  const bool entry_cancelled = value.cancelled_entry_quantity > quantity_epsilon;
  const bool position_closed = value.remaining_position_size <= quantity_epsilon &&
                               value.closed_position_size > quantity_epsilon;
  const bool exit_pending = order.pending_exit_reason != 0;
  const bool exit_partial = value.closed_position_size > quantity_epsilon;
  const bool exit_cancelled = value.cancelled_exit_quantity > quantity_epsilon;

  // Step 2: Build the ABI view with derived statuses.
  return {
      .id = value.id,
      .signal = value.signal,
      .entry_status =
          compute_entry_status(entry_pending, entry_partial, entry_cancelled),
      .exit_status =
          compute_exit_status(position_closed, exit_pending, exit_partial,
                              exit_cancelled),
      .is_closed = value.is_closed,
      .pending_exit_reason = order.pending_exit_reason,
      .entry_price = value.entry_price,
      .stop_loss = value.stop_loss,
      .take_profit = value.take_profit,
      .strategy_quantity = value.strategy_quantity,
      .requested_position_size = value.requested_position_size,
      .position_size = value.position_size,
      .remaining_entry_quantity = value.remaining_entry_quantity,
      .remaining_position_size = value.remaining_position_size,
      .closed_position_size = value.closed_position_size,
      .realized_profit_loss = value.realized_profit_loss,
      .open_timestamp_micros = value.open_timestamp_micros,
  };
}

// === Timestamps ============================================================

void copy_timestamp(char *destination, const char *source) {
  // Step 1: Copy the source bytes without the terminator.
  const auto length = std::strlen(source);
  std::memcpy(destination, source, length);
  // Step 2: Append the null terminator at the tail.
  destination[length] = '\0';
}

bool timestamp_parts(const char *timestamp, int &year, unsigned &month,
                     unsigned &day, int &minute) {
  // Step 1: Validate the timestamp buffer, length, and fixed separators.
  if (timestamp == nullptr ||
      std::memchr(timestamp, '\0', timestamp_capacity) == nullptr ||
      std::strlen(timestamp) < 16 || timestamp[4] != '-' ||
      timestamp[7] != '-' || timestamp[10] != ' ' || timestamp[13] != ':') {
    return false;
  }
  // Step 2: Verify the numeric positions contain only digits.
  const auto digit = [](char character) {
    return character >= '0' && character <= '9';
  };
  for (const int index : {0, 1, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15}) {
    if (!digit(timestamp[index])) {
      return false;
    }
  }
  // Step 3: Parse year, month, day, hour, and minute.
  year = (timestamp[0] - '0') * 1000 + (timestamp[1] - '0') * 100 +
         (timestamp[2] - '0') * 10 + timestamp[3] - '0';
  month = static_cast<unsigned>((timestamp[5] - '0') * 10 + timestamp[6] - '0');
  day = static_cast<unsigned>((timestamp[8] - '0') * 10 + timestamp[9] - '0');
  const auto hour = (timestamp[11] - '0') * 10 + timestamp[12] - '0';
  const auto minute_value = (timestamp[14] - '0') * 10 + timestamp[15] - '0';
  const std::chrono::year_month_day date{std::chrono::year{year},
                                         std::chrono::month{month},
                                         std::chrono::day{day}};
  // Step 4: Reject invalid calendar dates and out-of-range times.
  if (!date.ok() || hour > 23 || minute_value > 59) {
    return false;
  }
  // Step 5: Emit minute-of-day and return success.
  minute = hour * 60 + minute_value;
  return true;
}

bool event_is_active(const NkbBacktestInputCandle &candle,
                     const NkbBacktestRuntimeConfig &config) {
  // Step 1: Reject events outside the configured timestamp range.
  if (candle.timestamp_micros < config.from_timestamp_micros ||
      candle.timestamp_micros > config.to_timestamp_micros) {
    return false;
  }
  // Step 2: Parse the candle timestamp components.
  int year = 0;
  unsigned month = 0;
  unsigned day = 0;
  int minute = 0;
  if (!timestamp_parts(candle.timestamp, year, month, day, minute)) {
    return false;
  }
  // Step 3: Compute the ISO weekday and reject excluded days.
  const auto date =
      std::chrono::sys_days{std::chrono::year{year} /
                            std::chrono::month{month} / std::chrono::day{day}};
  const auto weekday = std::chrono::weekday{date}.iso_encoding();
  if ((config.excluded_weekdays_mask & (1u << (weekday - 1))) != 0) {
    return false;
  }
  // Step 4: Enforce the active-minute window, supporting wrap-around.
  return config.active_from_minute <= config.active_until_minute
             ? minute >= config.active_from_minute &&
                   minute <= config.active_until_minute
             : minute >= config.active_from_minute ||
                   minute <= config.active_until_minute;
}

// === Random state ==========================================================

std::uint32_t next_random(std::uint32_t &state) {
  // Step 1: Advance the xorshift32 state and return the new value.
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}

double unit_random(std::uint32_t &state) {
  // Step 1: Convert the next random value into a uniform [0, 1] double.
  return static_cast<double>(next_random(state)) /
         static_cast<double>(std::numeric_limits<std::uint32_t>::max());
}

// === Price and slippage ====================================================

std::int32_t execution_price_source(std::int32_t phase, bool is_ask,
                                    double quote) {
  // Step 1: Map phase + side + quote availability into an ABI source code.
  return std::isfinite(quote) ? (is_ask ? 14 : 7) + phase : phase;
}

double point_side_price(const NkbIntrabarPoint &point, bool is_ask) {
  // Step 1: Pick the requested side, falling back to mid if not finite.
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
  // Step 1: Skip slippage entirely when disabled or quantity is non-positive.
  if (config.slippage_enabled == 0 || quantity <= 0.0) {
    execution_price = reference_price;
    return NKB_STATUS_OK;
  }
  // Step 2: Start from the configured fixed slippage and build a point-local
  //         candle view for the dynamic model.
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
  // Step 3: Mode 1 uses the dynamic slippage model.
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
    // Step 4: Mode 2 uses the random slippage model.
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
  // Step 5: Decide the adverse direction, possibly randomly per event.
  bool adverse = config.slippage_direction == 0;
  if (!adverse) {
    adverse = (next_random(random_state) & 1u) != 0;
  }
  // Step 6: Flip the effective side and apply the slippage to the reference
  //         price.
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
  // Step 7: Emit the final execution price.
  execution_price = *value;
  return NKB_STATUS_OK;
}

// === Fill quantity =========================================================

std::int32_t fill_quantity_for_event(double requested, double remaining,
                                     const NkbBacktestRuntimeConfig &config,
                                     const NkbIntrabarPoint &point,
                                     double &quantity) {
  // Step 1: Enable capacity-based partial fill only in mode 1.
  const bool use_capacity =
      config.partial_fill_enabled != 0 && config.partial_fill_mode == 1;
  double capacity = 0.0;
  // Step 2: Compute the per-event capacity when mode 1 is active.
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
  // Step 3: Derive the partial-fill ratio from the mode.
  const auto ratio = config.partial_fill_enabled == 0     ? 1.0
                     : config.partial_fill_mode == 0 ? config.partial_fill_ratio
                                                     : 1.0;
  // Step 4: Delegate to the shared fill-quantity helper.
  return fill_quantity(requested, remaining, capacity, ratio, use_capacity,
                       quantity);
}

// === Transaction costs =====================================================

std::int32_t
apply_transaction_costs(const NkbBacktestRuntimeConfig &config,
                        RuntimeOrder &order, std::int32_t side, double quantity,
                        double price,
                        std::array<double, cost_component_count> &costs) {
  // Step 1: Zero the cost output buffer.
  costs.fill(0.0);
  // Step 2: Skip transaction costs when disabled.
  if (config.trade_costs_enabled == 0) {
    return NKB_STATUS_OK;
  }
  // Step 3: Prepare per-side scratch arrays for the transaction components.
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
  // Step 4: Compute the transaction costs.
  const auto status = backtest_transaction_costs(
      rates.data(), methods.data(), enabled.data(), applies_to.data(),
      already_charged.data(), transaction_component_count, side, quantity,
      config.quantity_multiplier, price, transaction_costs.data(),
      output_applies.data(), newly_charged.data());
  if (status != NKB_STATUS_OK) {
    return status;
  }
  // Step 5: Copy the computed transaction costs into the output buffer.
  std::copy(transaction_costs.begin(), transaction_costs.end(), costs.begin());
  // Step 6: Mark any newly charged components on this side.
  for (std::size_t index = 0; index < transaction_component_count; ++index) {
    if (newly_charged[index] != 0) {
      order.charged[static_cast<std::size_t>(side)][index] = 1;
    }
  }
  return NKB_STATUS_OK;
}

// === Holding costs =========================================================

bool is_holding_component_eligible(std::size_t index, bool is_long) {
  // Step 1: The final component applies only to short positions.
  return index != transaction_component_count || !is_long;
}

bool is_holding_component_applicable(const NkbBacktestRuntimeConfig &config,
                                     std::size_t index, bool is_long) {
  // Step 1: Skip ineligible components.
  if (!is_holding_component_eligible(index, is_long)) {
    return false;
  }
  // Step 2: Skip disabled components.
  if (config.trade_cost_component_enabled[index] == 0) {
    return false;
  }
  // Step 3: Respect the applies_to filter (0 = both, 1 = short, 2 = long).
  const auto applies_to = config.trade_cost_applies_to[index];
  if (applies_to == 0) {
    return true;
  }
  return is_long ? applies_to == 2 : applies_to == 1;
}

std::int32_t
apply_holding_costs(const NkbBacktestRuntimeConfig &config, bool is_long,
                    double notional_days,
                    std::array<double, cost_component_count> &costs) {
  // Step 1: Skip holding costs when trade costs are disabled.
  if (config.trade_costs_enabled == 0) {
    return NKB_STATUS_OK;
  }
  // Step 2: Add each eligible holding component to the cost totals.
  for (std::size_t index = transaction_component_count;
       index < cost_component_count; ++index) {
    if (!is_holding_component_applicable(config, index, is_long)) {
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
    // Step 3: Accumulate the holding cost into its slot.
    costs[index] += value[0];
    if (!std::isfinite(costs[index])) {
      return NKB_STATUS_OVERFLOW;
    }
  }
  return NKB_STATUS_OK;
}

// === Fill recording ========================================================

std::int32_t record_entry_fill_costs(const NkbBacktestRuntimeConfig &config,
                                     const NkbIntrabarPoint &point,
                                     const NkbCandle &candle,
                                     double fill_quantity,
                                     double reference_price, bool is_buy,
                                     std::uint32_t &random_state,
                                     double &execution_price) {
  // Step 1: Bypass slippage when disabled.
  if (config.slippage_enabled == 0) {
    execution_price = reference_price;
    return NKB_STATUS_OK;
  }
  // Step 2: Delegate to the slippage calculator for entry fills.
  return calculate_slippage(config, point, candle, reference_price,
                            fill_quantity, true, is_buy, random_state,
                            execution_price);
}

std::int32_t add_entry_fill(const NkbBacktestRuntimeConfig &config,
                            const NkbBacktestInputCandle &candle,
                            const NkbIntrabarPoint &point, RuntimeOrder &order,
                            double fill_quantity, double reference_price,
                            std::int32_t price_source,
                            bool price_already_slipped,
                            std::vector<NkbBacktestRuntimeFill> &fills,
                            double &capital, std::uint32_t &random_state) {
  // Step 1: Compute the execution price, applying slippage if needed.
  double execution_price = reference_price;
  if (config.slippage_enabled != 0 && !price_already_slipped) {
    const auto slippage_status = calculate_slippage(
        config, point, candle.candle, reference_price, fill_quantity, true,
        order.value.signal == 1, random_state, execution_price);
    if (slippage_status != NKB_STATUS_OK) {
      return slippage_status;
    }
  }
  // Step 2: Capture the requested entry quantity before mutating the order.
  const auto requested_quantity = order.value.remaining_entry_quantity;
  // Step 3: Run entry fill accounting.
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
  // Step 4: Compute transaction costs for this entry fill.
  std::array<double, cost_component_count> costs{};
  const auto cost_status = apply_transaction_costs(
      config, order, 0, fill_quantity, execution_price, costs);
  if (cost_status != NKB_STATUS_OK) {
    return cost_status;
  }
  // Step 5: Persist the accounting results back into the order.
  order.value.entry_price = accounting->entry_price;
  order.value.position_size = accounting->position_size;
  order.value.risk_amount = accounting->risk_amount;
  order.value.remaining_entry_quantity = accounting->remaining_entry_quantity;
  order.value.remaining_position_size = accounting->remaining_position_size;
  // Step 6: Subtract the costs from both capital and realized PnL.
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
  // Step 7: Accumulate the running cost totals.
  adjustment_status = update_cost_totals(order.value, costs);
  if (adjustment_status != NKB_STATUS_OK) {
    return adjustment_status;
  }
  // Step 8: Record the entry lot for future holding-cost calculations.
  order.entry_lots.push_back(NkbBacktestEntryLot{
      .quantity = fill_quantity,
      .price = execution_price,
      .timestamp = candle.timestamp_micros / 1'000'000,
  });
  // Step 9: Emit the runtime fill record.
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
  // Step 10: Bump the fill counter and validate the resulting capital.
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
  // Step 1: Compute the execution price, applying slippage if enabled.
  double execution_price = reference_price;
  if (config.slippage_enabled != 0) {
    const auto slippage_status = calculate_slippage(
        config, point, candle.candle, reference_price, fill_quantity, false,
        order.value.signal != 1, random_state, execution_price);
    if (slippage_status != NKB_STATUS_OK) {
      return slippage_status;
    }
  }
  // Step 2: Compute transaction costs for this exit fill.
  std::array<double, cost_component_count> costs{};
  auto cost_status = apply_transaction_costs(config, order, 1, fill_quantity,
                                             execution_price, costs);
  if (cost_status != NKB_STATUS_OK) {
    return cost_status;
  }

  // Step 3: When trade costs are enabled, consume the entry lots to derive the
  //         notional-days for holding costs.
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
    // Step 4: Add holding costs to the accumulated cost buffer.
    cost_status = apply_holding_costs(config, order.value.signal == 1,
                                      notional_days, costs);
    if (cost_status != NKB_STATUS_OK) {
      return cost_status;
    }
  }

  // Step 5: Run exit fill accounting.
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

  // Step 6: Persist the accounting results back into the order.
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
  // Step 7: Apply the net PnL to the running capital.
  const auto capital_status =
      adjust_capital(capital, &accounting->net_profit_loss, 1);
  if (capital_status != NKB_STATUS_OK) {
    return capital_status;
  }

  // Step 8: Emit the runtime fill record.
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
  // Step 9: Bump the fill counter and validate the resulting capital.
  ++order.value.fill_count;
  return std::isfinite(capital) ? NKB_STATUS_OK : NKB_STATUS_OVERFLOW;
}

// === Entry order preparation ===============================================

NkbBacktestRuntimeOrder prepare_entry_order(
    const NkbBacktestRuntimeConfig &config,
    const NkbBacktestInputCandle &candle, const NkbStrategyDecision &decision,
    const NkbBacktestEntryPreparationResult &prepared, double entry_price,
    std::uint64_t id, double capital) {
  // Step 1: Initialize the ABI order view from the decision + preparation.
  NkbBacktestRuntimeOrder order{};
  order.id = id;
  order.open_timestamp_micros = candle.timestamp_micros;
  order.signal = decision.signal;
  order.entry_price = entry_price;
  order.stop_loss = static_cast<double>(decision.stop_loss) / strategy_scale;
  order.take_profit = static_cast<double>(decision.take_profit) / strategy_scale;
  order.strategy_quantity = prepared.strategy_quantity;
  order.quantity_multiplier = config.quantity_multiplier;
  order.pnl_multiplier = prepared.pnl_multiplier;
  order.requested_position_size = prepared.requested_position_size;
  order.remaining_entry_quantity = prepared.requested_position_size;
  order.requested_risk_amount = prepared.requested_risk_amount;
  order.capital_at_open = capital;
  order.first_fill_index = 0;
  // Step 2: Copy the opening timestamp string.
  copy_timestamp(order.open_timestamp, candle.timestamp);
  return order;
}

std::int32_t check_entry_margin(const NkbBacktestRuntimeConfig &config,
                                double position_size, double entry_price,
                                double capital, RuntimeOrder &order) {
  // Step 1: Skip the check when margin rate is zero; otherwise run the margin
  //         calculation.
  const auto margin =
      config.initial_margin_rate > 0.0
          ? check_initial_margin(NkbBacktestMarginInput{
                .position_size = position_size,
                .entry_price = entry_price,
                .initial_margin_rate = config.initial_margin_rate,
                .available_capital = capital,
            })
          : std::expected<NkbBacktestMarginResult, MarginCheckError>{
                NkbBacktestMarginResult{1, 0.0}};
  if (!margin) {
    return NKB_STATUS_INVALID_VALUE;
  }
  // Step 2: Record the requested initial margin on the order.
  order.requested_initial_margin = margin->required_initial_margin;
  // Step 3: Report insufficient-margin as a typed status.
  return margin->has_sufficient_capital != 0 ? NKB_STATUS_OK
                                             : NKB_STATUS_INSUFFICIENT_MARGIN;
}

std::int32_t make_entry_order(const NkbBacktestRuntimeConfig &config,
                              const NkbBacktestInputCandle &candle,
                              const NkbIntrabarPoint &point,
                              const NkbStrategyDecision &decision,
                              double capital, std::uint64_t id,
                              RuntimeOrder &order, double &fill_quantity,
                              std::int32_t &price_source, double &fill_price,
                              std::uint32_t &random_state) {
  // Step 1: Resolve the entry price from the appropriate side of the book.
  const bool is_long = decision.signal == 1;
  const auto quote = is_long ? point.ask : point.bid;
  const auto entry_price = point_side_price(point, is_long);
  // Step 2: Reject malformed decisions or non-positive entry prices.
  if (!std::isfinite(entry_price) || entry_price <= 0.0 ||
      decision.has_stop_loss == 0 || decision.has_take_profit == 0 ||
      decision.has_quantity == 0) {
    return NKB_STATUS_INVALID_VALUE;
  }
  // Step 3: Run entry preparation to derive the position sizing.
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
  // Step 4: Surface the preparation rejection as a typed status.
  if (prepared->rejection_reason != 0) {
    return NKB_STATUS_UNSUPPORTED_VALUE;
  }
  // Step 5: Build the runtime order and record its price source.
  order = {};
  order.value = prepare_entry_order(config, candle, decision, *prepared,
                                    entry_price, id, capital);
  price_source = execution_price_source(point.phase, is_long, quote);
  // Step 6: Derive the initial fill quantity for this event.
  auto margin_price = entry_price;
  const auto fill_status = fill_quantity_for_event(
      prepared->requested_position_size, prepared->requested_position_size,
      config, point, fill_quantity);
  if (fill_status != NKB_STATUS_OK) {
    return fill_status;
  }
  // Step 7: Apply slippage and use the resulting price for margin.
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
  // Step 8: Validate margin against the requested position size.
  return check_entry_margin(config, prepared->requested_position_size,
                            margin_price, capital, order);
}

// === Runtime state =========================================================

// Step 1: Encapsulate the mutable runtime state across one backtest run.
struct RuntimeState {
  double capital = 0.0;
  double total_cash_flow_amount = 0.0;
  std::uint64_t processed_events = 0;
  std::int64_t open_order_index = -1;
  std::vector<NkbStrategyRelatedPair> related_context;
  std::vector<std::uint64_t> next_related_candle;
  std::uint64_t visible_fundamental_count = 0;
  std::uint64_t visible_news_count = 0;
  std::uint64_t visible_strategy_cash_flow_count = 0;
  std::uint32_t random_state = 0;
  std::vector<RuntimeOrder> runtime_orders;
  std::vector<NkbBacktestRuntimeFill> runtime_fills;
  std::vector<NkbBacktestRuntimeCashFlow> runtime_cash_flows;
  std::vector<std::uint8_t> cash_flow_processed;
  std::vector<std::uint64_t> cash_flow_order;
  std::vector<std::uint64_t> available_cash_flows;
  std::uint64_t cash_flow_cursor = 0;
};

// === Runtime preparation ===================================================

std::vector<std::uint64_t> sort_cash_flows_by_availability(
    const NkbBacktestCashFlow *cash_flows, std::uint64_t cash_flow_count) {
  // Step 1: Build an index vector [0, N).
  std::vector<std::uint64_t> order(static_cast<std::size_t>(cash_flow_count));
  std::iota(order.begin(), order.end(), 0);
  // Step 2: Stable-sort indices by availability timestamp.
  std::stable_sort(order.begin(), order.end(),
                   [cash_flows](std::uint64_t left, std::uint64_t right) {
                     return cash_flows[left].available_timestamp_micros <
                            cash_flows[right].available_timestamp_micros;
                   });
  // Step 3: Return the sorted index order.
  return order;
}

std::vector<NkbStrategyRelatedPair> build_related_context(
    const NkbBacktestRuntimeConfig &config) {
  // Step 1: Prepare one visible related-pair slot per configured pair.
  std::vector<NkbStrategyRelatedPair> context(
      static_cast<std::size_t>(config.strategy_related_pair_count));
  // Step 2: Copy static fields (id, timeframe, symbols) into each slot.
  for (std::size_t index = 0; index < context.size(); ++index) {
    const auto &source = config.strategy_related_pairs[index];
    context[index].market_pair_id = source.market_pair_id;
    context[index].timeframe_type_id = source.timeframe_type_id;
    context[index].base = source.base;
    context[index].quote = source.quote;
  }
  // Step 3: Return the prepared context.
  return context;
}

void initialize_runtime_state(RuntimeState &state,
                              const NkbBacktestRuntimeConfig &config,
                              std::uint64_t event_capacity,
                              std::uint64_t cash_flow_count) {
  // Step 1: Seed capital and the random state.
  state.capital = config.initial_capital;
  state.random_state =
      config.random_seed == 0 ? 0x9e3779b9u : config.random_seed;
  // Step 2: Reserve capacity for the runtime collections.
  state.runtime_orders.reserve(static_cast<std::size_t>(
      std::min<std::uint64_t>(event_capacity, 4096)));
  state.runtime_fills.reserve(static_cast<std::size_t>(
      std::min<std::uint64_t>(event_capacity * 2, 8192)));
  state.runtime_cash_flows.reserve(static_cast<std::size_t>(cash_flow_count));
  // Step 3: Prepare the related-pair context and per-pair cursors.
  state.related_context = build_related_context(config);
  state.next_related_candle.assign(state.related_context.size(), 1);
  // Step 4: Prepare cash-flow bookkeeping.
  state.cash_flow_processed.assign(static_cast<std::size_t>(cash_flow_count), 0);
  state.available_cash_flows.reserve(static_cast<std::size_t>(cash_flow_count));
}

// === Validation ============================================================

std::int32_t validate_candle_series(const NkbBacktestInputCandle *candles,
                                    std::uint64_t candle_count) {
  // Step 1: Track the previous timestamp to enforce monotonicity.
  int64_t previous_timestamp = std::numeric_limits<int64_t>::min();
  for (uint64_t index = 0; index < candle_count; ++index) {
    // Step 2: Reject unterminated timestamps and non-monotonic timestamps.
    if (std::memchr(candles[index].timestamp, '\0',
                    sizeof(candles[index].timestamp)) == nullptr ||
        (index > 0 && candles[index].timestamp_micros < previous_timestamp)) {
      return NKB_STATUS_INVALID_ARGUMENT;
    }
    // Step 3: Reject unparseable timestamp strings.
    int year = 0;
    unsigned month = 0;
    unsigned day = 0;
    int minute = 0;
    if (!timestamp_parts(candles[index].timestamp, year, month, day, minute)) {
      return NKB_STATUS_INVALID_VALUE;
    }
    // Step 4: Record the current timestamp for the next iteration.
    previous_timestamp = candles[index].timestamp_micros;
  }
  return NKB_STATUS_OK;
}

std::int32_t validate_cash_flow_series(const NkbBacktestCashFlow *cash_flows,
                                       std::uint64_t cash_flow_count) {
  // Step 1: Validate each cash-flow entry.
  for (uint64_t index = 0; index < cash_flow_count; ++index) {
    const auto &flow = cash_flows[index];
    if (!valid_flag(flow.has_ex_date) || !std::isfinite(flow.amount_per_unit)) {
      return NKB_STATUS_INVALID_VALUE;
    }
  }
  return NKB_STATUS_OK;
}

// === Event context =========================================================

void update_related_pair_visibility(
    const NkbBacktestRuntimeConfig &config, std::int64_t event_timestamp,
    std::vector<NkbStrategyRelatedPair> &related_context,
    std::vector<std::uint64_t> &next_related_candle) {
  // Step 1: Advance each related pair's visible candle up to the event time.
  for (std::size_t index = 0; index < related_context.size(); ++index) {
    const auto &series = config.strategy_related_pairs[index];
    auto &visible_pair = related_context[index];
    while (next_related_candle[index] < series.candle_count &&
           series.candles[next_related_candle[index]].timestamp_micros <=
               event_timestamp) {
      visible_pair.candle = series.candles[next_related_candle[index] - 1];
      visible_pair.has_candle = 1;
      ++next_related_candle[index];
    }
  }
}

void update_observation_visibility(const NkbBacktestRuntimeConfig &config,
                                   std::int64_t event_timestamp,
                                   RuntimeState &state) {
  // Step 1: Advance the visible fundamental-observation cursor.
  while (state.visible_fundamental_count <
             config.strategy_fundamental_observation_count &&
         config.strategy_fundamental_observations
                 [state.visible_fundamental_count]
                     .visible_at_timestamp_micros <= event_timestamp) {
    ++state.visible_fundamental_count;
  }
  // Step 2: Advance the visible news cursor (requires both timestamps to have
  //         passed).
  while (state.visible_news_count < config.strategy_news_item_count &&
         config.strategy_news_items[state.visible_news_count]
                 .available_at_timestamp_micros <= event_timestamp &&
         config.strategy_news_items[state.visible_news_count]
                 .published_at_timestamp_micros <= event_timestamp) {
    ++state.visible_news_count;
  }
  // Step 3: Advance the visible strategy cash-flow cursor.
  while (state.visible_strategy_cash_flow_count <
             config.strategy_cash_flow_count &&
         config.strategy_cash_flows[state.visible_strategy_cash_flow_count]
                 .visible_at_timestamp_micros <= event_timestamp) {
    ++state.visible_strategy_cash_flow_count;
  }
}

void update_event_visibility(const NkbBacktestRuntimeConfig &config,
                             std::int64_t event_timestamp,
                             RuntimeState &state) {
  // Step 1: Update related-pair visibility.
  update_related_pair_visibility(config, event_timestamp, state.related_context,
                                 state.next_related_candle);
  // Step 2: Update observation visibility (fundamental, news, cash flow).
  update_observation_visibility(config, event_timestamp, state);
}

NkbStrategyContext build_strategy_context(const NkbBacktestRuntimeConfig &config,
                                          const RuntimeState &state) {
  // Step 1: Populate scalar fields (capital, pnl multiplier).
  NkbStrategyContext context{};
  context.current_capital = state.capital;
  context.pnl_per_price_unit = config.pnl_per_price_unit;
  // Step 2: Populate the active order view when an order is open.
  if (state.open_order_index >= 0) {
    context.has_active_order = 1;
    context.active_order = strategy_active_order(
        state.runtime_orders[static_cast<std::size_t>(state.open_order_index)]);
  }
  // Step 3: Populate related-pair, fundamental, cash-flow, and news slices.
  context.related_pairs = state.related_context.data();
  context.related_pair_count = state.related_context.size();
  context.fundamental_observations = config.strategy_fundamental_observations;
  context.fundamental_observation_count = state.visible_fundamental_count;
  context.cash_flows = config.strategy_cash_flows;
  context.cash_flow_count = state.visible_strategy_cash_flow_count;
  context.news_items = config.strategy_news_items;
  context.news_item_count = state.visible_news_count;
  return context;
}

NkbStrategyEvent build_strategy_event(const NkbBacktestInputCandle &candle,
                                      const NkbIntrabarPoint &point,
                                      const NkbBacktestInputCandle *candles,
                                      std::uint64_t candle_index) {
  // Step 1: Determine whether a previous candle exists.
  const bool has_previous = candle_index > 0;
  // Step 2: Reference the previous candle (or the current candle as a
  //         fallback when there is none).
  const auto &previous = candles[candle_index > 0 ? candle_index - 1 : 0];
  // Step 3: Build the ABI event view.
  return NkbStrategyEvent{
      .phase = point.phase,
      .timestamp = candle.timestamp,
      .current_price = point.mid,
      .current_bid = point.bid,
      .current_ask = point.ask,
      .has_previous_candle = has_previous ? 1 : 0,
      .previous_low = has_previous ? previous.candle.low : 0.0,
      .previous_high = has_previous ? previous.candle.high : 0.0,
      .previous_bid_low = has_previous ? previous.candle.bid_low : 0.0,
      .previous_ask_high = has_previous ? previous.candle.ask_high : 0.0,
      .previous_closes = nullptr,
      .previous_close_count = 0,
  };
}

void record_decision(NkbBacktestRuntimeDecision &event_result,
                     const NkbBacktestInputCandle &candle,
                     const NkbIntrabarPoint &point,
                     const NkbStrategyDecision &decision, bool active_event) {
  // Step 1: Reset the decision record.
  event_result = {};
  // Step 2: Copy timestamp and phase information.
  copy_timestamp(event_result.timestamp, candle.timestamp);
  event_result.phase = point.phase;
  event_result.is_active = active_event ? 1 : 0;
  // Step 3: Copy market point data.
  event_result.mid = point.mid;
  event_result.source_high = point.source_high;
  event_result.source_low = point.source_low;
  event_result.bid = point.bid;
  event_result.ask = point.ask;
  event_result.volume = point.volume;
  event_result.volume_type = point.volume_type;
  // Step 4: Copy the strategy decision fields (scaled back to raw values).
  event_result.signal = decision.signal;
  event_result.has_stop_loss = decision.has_stop_loss;
  event_result.stop_loss =
      static_cast<double>(decision.stop_loss) / strategy_scale;
  event_result.has_take_profit = decision.has_take_profit;
  event_result.take_profit =
      static_cast<double>(decision.take_profit) / strategy_scale;
  event_result.has_quantity = decision.has_quantity;
  event_result.quantity =
      static_cast<double>(decision.quantity) / strategy_scale;
}

// === Cash flow processing ==================================================

void collect_available_cash_flows(const NkbBacktestCashFlow *cash_flows,
                                  std::uint64_t cash_flow_count,
                                  std::int64_t event_timestamp,
                                  RuntimeState &state) {
  // Step 1: Drain every cash flow whose availability is <= the event time
  //         into the available list.
  while (state.cash_flow_cursor < cash_flow_count &&
         cash_flows[state.cash_flow_order[state.cash_flow_cursor]]
                 .available_timestamp_micros <= event_timestamp) {
    state.available_cash_flows.push_back(
        state.cash_flow_order[state.cash_flow_cursor++]);
  }
}

std::int32_t process_cash_flows_for_event(
    const NkbBacktestCashFlow *cash_flows,
    const NkbBacktestRuntimeConfig &config,
    const NkbBacktestInputCandle &candle, RuntimeState &state) {
  // Step 1: Skip when cash flows are disabled or the event is before the
  //         backtest start.
  if (config.cash_flows_enabled == 0 ||
      candle.timestamp_micros < config.from_timestamp_micros) {
    return NKB_STATUS_OK;
  }
  // Step 2: Iterate every currently available cash flow.
  for (const auto flow_index : state.available_cash_flows) {
    // Step 3: Skip already-processed cash flows.
    if (state.cash_flow_processed[flow_index] != 0) {
      continue;
    }
    const auto &flow = cash_flows[flow_index];
    // Step 4: Determine whether an open position exists to receive the flow.
    const bool has_open_position =
        state.open_order_index >= 0 &&
        state.runtime_orders[static_cast<std::size_t>(state.open_order_index)]
                .value.remaining_position_size > quantity_epsilon;
    // Step 5: Run cash-flow eligibility.
    NkbBacktestCashFlowEligibilityResult eligibility{};
    const auto cash_status = evaluate_cash_flow(
        NkbBacktestCashFlowEligibilityInput{
            .include_cash_flows = 1,
            .event_type = flow.event_type,
            .has_ex_date = flow.has_ex_date,
            .ex_date_timestamp_micros = flow.ex_date_timestamp_micros,
            .available_timestamp_micros = flow.available_timestamp_micros,
            .candle_timestamp_micros = candle.timestamp_micros,
            .status = flow.status,
            .already_processed = 0,
            .has_open_position = has_open_position ? 1 : 0,
            .amount_per_unit = flow.amount_per_unit,
            .quantity =
                has_open_position
                    ? state
                          .runtime_orders[static_cast<std::size_t>(
                              state.open_order_index)]
                          .value.remaining_position_size
                    : 0.0,
            .is_long =
                !has_open_position ||
                        state
                                .runtime_orders[static_cast<std::size_t>(
                                    state.open_order_index)]
                                .value.signal == 1
                    ? 1
                    : 0,
        },
        eligibility);
    if (cash_status != NKB_STATUS_OK) {
      return cash_status;
    }
    // Step 6: Skip flows that are not yet eligible.
    if (eligibility.is_eligible == 0) {
      continue;
    }
    // Step 7: Mark the flow as processed regardless of position state.
    state.cash_flow_processed[flow_index] = 1;
    if (!has_open_position) {
      continue;
    }
    // Step 8: Apply the amount to capital and track the running total.
    const auto order_id =
        state.runtime_orders[static_cast<std::size_t>(state.open_order_index)]
            .value.id;
    const auto capital_status = adjust_capital(state.capital, &eligibility.amount, 1);
    if (capital_status != NKB_STATUS_OK) {
      return capital_status;
    }
    state.total_cash_flow_amount += eligibility.amount;
    if (!std::isfinite(state.total_cash_flow_amount)) {
      return NKB_STATUS_OVERFLOW;
    }
    // Step 9: Emit the runtime cash-flow event.
    NkbBacktestRuntimeCashFlow cash_flow_event{};
    cash_flow_event.event_id = flow.id;
    cash_flow_event.event_type = flow.event_type;
    cash_flow_event.status = flow.status;
    cash_flow_event.ex_date_timestamp_micros = flow.ex_date_timestamp_micros;
    cash_flow_event.available_timestamp_micros =
        flow.available_timestamp_micros;
    cash_flow_event.order_id = order_id;
    cash_flow_event.timestamp_micros = candle.timestamp_micros;
    cash_flow_event.quantity =
        state.runtime_orders[static_cast<std::size_t>(state.open_order_index)]
            .value.remaining_position_size;
    cash_flow_event.amount_per_unit = flow.amount_per_unit;
    cash_flow_event.amount = eligibility.amount;
    state.runtime_cash_flows.push_back(cash_flow_event);
  }
  return NKB_STATUS_OK;
}

// === Open order processing =================================================

std::int32_t try_partial_entry_fill(
    const NkbBacktestRuntimeConfig &config, const NkbBacktestInputCandle &candle,
    const NkbIntrabarPoint &point, RuntimeOrder &order, bool has_capacity,
    double &remaining_capacity, std::vector<NkbBacktestRuntimeFill> &fills,
    double &capital, std::uint32_t &random_state) {
  // Step 1: Skip when the entry is already complete, partial fill is off, or
  //         the current phase does not permit filling.
  if (order.value.remaining_entry_quantity <= quantity_epsilon ||
      config.partial_fill_enabled == 0 ||
      (config.partial_fill_mode != 1 && point.phase != NKB_PHASE_OPEN)) {
    return NKB_STATUS_OK;
  }
  // Step 2: Compute the fill quantity for this event.
  double entry_quantity = 0.0;
  auto status =
      fill_quantity_for_event(order.value.requested_position_size,
                              order.value.remaining_entry_quantity, config,
                              point, entry_quantity);
  if (status != NKB_STATUS_OK) {
    return status;
  }
  // Step 3: Cap the fill quantity against the remaining event capacity.
  if (has_capacity) {
    entry_quantity = std::min(entry_quantity, remaining_capacity);
    remaining_capacity -= entry_quantity;
  }
  // Step 4: Skip when no meaningful quantity remains.
  if (entry_quantity <= quantity_epsilon) {
    return NKB_STATUS_OK;
  }
  // Step 5: Record the entry fill at the appropriate side price.
  const bool is_long = order.value.signal == 1;
  const auto reference = point_side_price(point, is_long);
  return add_entry_fill(
      config, candle, point, order, entry_quantity, reference,
      execution_price_source(point.phase, is_long,
                             is_long ? point.ask : point.bid),
      false, fills, capital, random_state);
}

void cancel_unfilled_entry_on_close(const NkbBacktestRuntimeConfig &config,
                                    const NkbIntrabarPoint &point,
                                    RuntimeOrder &order) {
  // Step 1: Cancel the remaining entry quantity at the close phase when the
  //         configured policy requests it.
  if (point.phase != NKB_PHASE_CLOSE ||
      order.value.remaining_entry_quantity <= quantity_epsilon ||
      config.partial_fill_enabled == 0 || config.unfilled_order_policy != 1) {
    return;
  }
  // Step 2: Move the remaining entry quantity into the cancelled bucket.
  order.value.cancelled_entry_quantity += order.value.remaining_entry_quantity;
  order.value.remaining_entry_quantity = 0.0;
}

std::int32_t update_order_excursion(const NkbBacktestInputCandle &candle,
                                    const NkbIntrabarPoint &point,
                                    RuntimeOrder &order,
                                    NkbBacktestRuntimeDecision &event_result) {
  // Step 1: Resolve the side-appropriate observed quote and mid fallback.
  const bool is_long = order.value.signal == 1;
  const auto observed_quote = is_long ? point.bid : point.ask;
  const bool has_observed_price =
      std::isfinite(observed_quote) || std::isfinite(point.mid);
  const auto observed_price =
      std::isfinite(observed_quote) ? observed_quote : point.mid;
  const auto observed_price_source =
      execution_price_source(point.phase, !is_long, observed_quote);
  // Step 2: Build the excursion input from the order state.
  const NkbBacktestExcursionInput excursion_input{
      .is_long = is_long ? 1 : 0,
      .bid_low = candle.candle.bid_low,
      .bid_high = candle.candle.bid_high,
      .ask_low = candle.candle.ask_low,
      .ask_high = candle.candle.ask_high,
      .low = candle.candle.low,
      .high = candle.candle.high,
      .has_adverse_extreme = order.has_adverse_extreme ? 1 : 0,
      .adverse_extreme = order.adverse_extreme,
      .has_favorable_extreme = order.has_favorable_extreme ? 1 : 0,
      .favorable_extreme = order.favorable_extreme,
      .has_observed_price = has_observed_price ? 1 : 0,
      .observed_price = observed_price,
      .stop_loss = order.value.stop_loss,
      .take_profit = order.value.take_profit,
      .has_stop_loss_distance = order.has_stop_loss_distance ? 1 : 0,
      .stop_loss_distance = order.stop_loss_distance,
      .has_take_profit_distance = order.has_take_profit_distance ? 1 : 0,
      .take_profit_distance = order.take_profit_distance,
  };
  // Step 3: Compute the updated excursion extremes.
  NkbBacktestExcursionResult excursion{};
  const auto excursion_status =
      update_excursion_extremes(excursion_input, excursion);
  if (excursion_status != NKB_STATUS_OK) {
    return excursion_status;
  }
  // Step 4: Record observed price info on the decision event.
  event_result.observation_order_id = order.value.id;
  event_result.has_observed_price = has_observed_price ? 1 : 0;
  event_result.observed_price = observed_price;
  event_result.observed_price_source = observed_price_source;
  // Step 5: Persist updated adverse extreme.
  if (excursion.update_adverse != 0) {
    order.has_adverse_extreme = true;
    order.adverse_extreme = excursion.adverse_price;
    event_result.update_adverse = 1;
    event_result.adverse_price = excursion.adverse_price;
    event_result.adverse_source = excursion.adverse_source;
  }
  // Step 6: Persist updated favorable extreme.
  if (excursion.update_favorable != 0) {
    order.has_favorable_extreme = true;
    order.favorable_extreme = excursion.favorable_price;
    event_result.update_favorable = 1;
    event_result.favorable_price = excursion.favorable_price;
    event_result.favorable_source = excursion.favorable_source;
  }
  // Step 7: Persist updated stop-loss distance.
  if (excursion.update_stop_loss != 0) {
    order.has_stop_loss_distance = true;
    order.stop_loss_distance = excursion.stop_loss_distance;
    order.closest_stop_loss_price = observed_price;
    order.closest_stop_loss_source = observed_price_source;
    event_result.update_stop_loss_distance = 1;
    event_result.stop_loss_distance = excursion.stop_loss_distance;
  }
  // Step 8: Persist updated take-profit distance.
  if (excursion.update_take_profit != 0) {
    order.has_take_profit_distance = true;
    order.take_profit_distance = excursion.take_profit_distance;
    order.closest_take_profit_price = observed_price;
    order.closest_take_profit_source = observed_price_source;
    event_result.update_take_profit_distance = 1;
    event_result.take_profit_distance = excursion.take_profit_distance;
  }
  return NKB_STATUS_OK;
}

std::int32_t process_order_exit(
    const NkbBacktestRuntimeConfig &config, const NkbBacktestInputCandle &candle,
    const NkbIntrabarPoint &point, RuntimeOrder &order,
    bool exit_was_pending, bool has_capacity, double &remaining_capacity,
    std::vector<NkbBacktestRuntimeFill> &fills, double &capital,
    std::uint32_t &random_state, std::int64_t &open_order_index) {
  // Step 1: Build the exit input from the current order state and point.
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
  // Step 2: Resolve the exit decision.
  NkbBacktestExitResult exit{};
  const auto status = resolve_order_exit(
      exit_input,
      order.value.remaining_position_size > quantity_epsilon ? 1 : 0, 0);
  if (!status) {
    return status_from_execution_error(status.error());
  }
  exit = *status;
  // Step 3: Skip when no exit reason was triggered.
  if (exit.reason == 0) {
    return NKB_STATUS_OK;
  }
  // Step 4: Cancel any unfilled entry and mark the exit as pending.
  order.value.cancelled_entry_quantity += order.value.remaining_entry_quantity;
  order.value.remaining_entry_quantity = 0.0;
  if (order.pending_exit_reason == 0) {
    order.pending_exit_reason = exit.reason;
    order.pending_exit_quantity = order.value.remaining_position_size;
  }
  // Step 5: Determine whether the exit is allowed to retry in this phase.
  const bool can_retry =
      config.partial_fill_enabled == 0 || config.partial_fill_mode == 1 ||
      !exit_was_pending || point.phase == NKB_PHASE_OPEN;
  double exit_quantity = 0.0;
  if (can_retry) {
    // Step 6: Compute the exit fill quantity for this event.
    auto fill_status = fill_quantity_for_event(
        order.pending_exit_quantity, order.value.remaining_position_size, config,
        point, exit_quantity);
    if (fill_status != NKB_STATUS_OK) {
      return fill_status;
    }
    // Step 7: Cap against remaining event capacity.
    if (has_capacity) {
      exit_quantity = std::min(exit_quantity, remaining_capacity);
      remaining_capacity -= exit_quantity;
    }
  }
  // Step 8: Record the exit fill when a meaningful quantity remains.
  if (exit_quantity > quantity_epsilon) {
    const auto fill_status = add_exit_fill(
        config, candle, point, order, exit_quantity, exit.price,
        exit.price_source, exit.reason, fills, capital, random_state);
    if (fill_status != NKB_STATUS_OK) {
      return fill_status;
    }
  }
  // Step 9: Finalize the order when the position is fully closed.
  if (order.value.remaining_position_size <= quantity_epsilon) {
    order.value.remaining_position_size = 0.0;
    order.value.is_closed = 1;
    order.value.close_reason = order.pending_exit_reason;
    order.value.capital_after_close = capital;
    copy_timestamp(order.value.close_timestamp, candle.timestamp);
    order.value.profit_loss = order.value.realized_profit_loss;
    open_order_index = -1;
    // Step 10: Otherwise cancel the remaining exit under the cancel policy.
  } else if (config.unfilled_order_policy == 1) {
    order.value.cancelled_exit_quantity += order.value.remaining_position_size;
    order.pending_exit_reason = 0;
    order.pending_exit_quantity = 0.0;
  }
  return NKB_STATUS_OK;
}

std::int32_t process_open_order(
    const NkbBacktestRuntimeConfig &config, const NkbBacktestInputCandle &candle,
    const NkbIntrabarPoint &point, RuntimeState &state, bool has_capacity,
    double &remaining_capacity, NkbBacktestRuntimeDecision &event_result) {
  // Step 1: Capture the current open order and its pending-exit flag.
  auto &order =
      state.runtime_orders[static_cast<std::size_t>(state.open_order_index)];
  const bool exit_was_pending = order.pending_exit_reason != 0;
  // Step 2: Attempt a partial entry fill for this event.
  auto status = try_partial_entry_fill(
      config, candle, point, order, has_capacity, remaining_capacity,
      state.runtime_fills, state.capital, state.random_state);
  if (status != NKB_STATUS_OK) {
    return status;
  }
  // Step 3: Cancel remaining entry quantity at the close phase.
  cancel_unfilled_entry_on_close(config, point, order);
  // Step 4: Update the excursion extremes on the decision event.
  status = update_order_excursion(candle, point, order, event_result);
  if (status != NKB_STATUS_OK) {
    return status;
  }
  // Step 5: Resolve any exit for this event.
  return process_order_exit(config, candle, point, order, exit_was_pending,
                            has_capacity, remaining_capacity,
                            state.runtime_fills, state.capital,
                            state.random_state, state.open_order_index);
}

// === New order processing ==================================================

bool is_entry_signal(std::int32_t signal) {
  // Step 1: Both long (1) and short (2) signals are entry signals.
  return signal == 1 || signal == 2;
}

std::int32_t process_new_entry(
    const NkbBacktestRuntimeConfig &config, const NkbBacktestInputCandle &candle,
    const NkbIntrabarPoint &point, const NkbStrategyDecision &decision,
    bool active_event, bool had_open_order, std::int64_t open_order_index,
    RuntimeState &state, double &remaining_capacity, bool has_capacity,
    NkbBacktestRuntimeDecision &event_result) {
  // Step 1: Skip when the event is inactive, an order already exists, or the
  //         signal is not an entry signal.
  if (!active_event || had_open_order || open_order_index >= 0 ||
      !is_entry_signal(decision.signal)) {
    return NKB_STATUS_OK;
  }
  // Step 2: Prepare a candidate entry order for this event.
  RuntimeOrder order{};
  double entry_quantity = 0.0;
  double entry_fill_price = 0.0;
  std::int32_t source = 0;
  const auto status = make_entry_order(
      config, candle, point, decision, state.capital,
      state.runtime_orders.size() + 1, order, entry_quantity, source,
      entry_fill_price, state.random_state);
  // Step 3: Translate rejected entries into a decision record.
  if (status == NKB_STATUS_UNSUPPORTED_VALUE ||
      status == NKB_STATUS_INSUFFICIENT_MARGIN) {
    event_result.entry_status = NKB_RUNTIME_ENTRY_REJECTED;
    event_result.rejection_reason =
        status == NKB_STATUS_INSUFFICIENT_MARGIN
            ? NKB_RUNTIME_REJECTION_INSUFFICIENT_MARGIN
            : NKB_RUNTIME_REJECTION_MINIMUM_QUANTITY;
    return NKB_STATUS_OK;
  }
  if (status != NKB_STATUS_OK) {
    return status;
  }
  // Step 4: Commit the new order into the runtime state.
  state.runtime_orders.push_back(std::move(order));
  state.open_order_index =
      static_cast<std::int64_t>(state.runtime_orders.size() - 1);
  auto &created =
      state.runtime_orders[static_cast<std::size_t>(state.open_order_index)];
  created.value.first_fill_index = state.runtime_fills.size();
  created.value.entry_price_source = source;
  created.value.entry_decision_index = state.processed_events;
  // Step 5: Record the initial fill when a meaningful quantity exists.
  if (entry_quantity > quantity_epsilon) {
    const auto fill_status = add_entry_fill(
        config, candle, point, created, entry_quantity, entry_fill_price,
        source, true, state.runtime_fills, state.capital, state.random_state);
    if (fill_status != NKB_STATUS_OK) {
      return fill_status;
    }
    if (has_capacity) {
      remaining_capacity = std::max(0.0, remaining_capacity - entry_quantity);
    }
  }
  // Step 6: Classify the resulting entry status and apply the cancel policy.
  if (created.value.remaining_entry_quantity <= quantity_epsilon) {
    event_result.entry_status = NKB_RUNTIME_ENTRY_FILLED;
  } else {
    event_result.entry_status = NKB_RUNTIME_ENTRY_PARTIAL;
    if (point.phase == NKB_PHASE_CLOSE &&
        config.partial_fill_enabled != 0 && config.unfilled_order_policy == 1) {
      created.value.cancelled_entry_quantity +=
          created.value.remaining_entry_quantity;
      created.value.remaining_entry_quantity = 0.0;
    }
  }
  return NKB_STATUS_OK;
}

// === Event loop ============================================================

// Step 1: Bundle the per-event capacity decision.
struct EventCapacity {
  bool has_capacity;
  double remaining;
};

std::int32_t compute_event_capacity(const NkbBacktestRuntimeConfig &config,
                                    const NkbIntrabarPoint &point,
                                    EventCapacity &capacity) {
  // Step 1: Capacity is only meaningful when partial-fill mode 1 is enabled.
  capacity.has_capacity =
      config.partial_fill_enabled != 0 && config.partial_fill_mode == 1;
  if (!capacity.has_capacity) {
    capacity.remaining = 0.0;
    return NKB_STATUS_OK;
  }
  // Step 2: Compute the candle capacity from the point's volume.
  const auto result = candle_capacity(
      std::isfinite(point.volume) ? std::optional<double>{point.volume}
                                  : std::nullopt,
      static_cast<CandleVolumeType>(point.volume_type),
      config.max_participation_rate);
  if (!result) {
    return NKB_STATUS_INVALID_VALUE;
  }
  // Step 3: Store the remaining capacity for the event.
  capacity.remaining = *result;
  return NKB_STATUS_OK;
}

std::int32_t execute_event_loop(
    const NkbBacktestInputCandle *candles, std::uint64_t candle_count,
    const NkbBacktestRuntimeConfig &config,
    const NkbBacktestCashFlow *cash_flows, NkbStrategyState &strategy_state,
    NkbBacktestRuntimeDecision *decisions, RuntimeState &state) {
  // Step 1: Iterate over every input candle.
  for (uint64_t candle_index = 0; candle_index < candle_count; ++candle_index) {
    const auto &input_candle = candles[candle_index];
    // Step 2: Expand the candle into its intrabar points.
    NkbIntrabarPoint points[event_count_per_candle]{};
    const auto intrabar_status = build_intrabar(&input_candle.candle, 1, points,
                                                event_count_per_candle);
    if (intrabar_status != NKB_STATUS_OK) {
      return intrabar_status;
    }
    // Step 3: Iterate over each intrabar point (event).
    for (uint64_t phase_index = 0; phase_index < event_count_per_candle;
         ++phase_index) {
      const auto &point = points[phase_index];
      // Step 4: Refresh what strategy data is visible at this timestamp.
      update_event_visibility(config, input_candle.timestamp_micros, state);

      // Step 5: Build the strategy context and event and call the strategy.
      const auto strategy_context = build_strategy_context(config, state);
      const auto strategy_event =
          build_strategy_event(input_candle, point, candles, candle_index);
      NkbStrategyDecision strategy_decision{};
      const auto strategy_status = nkb_strategy_step_v2(
          &strategy_state, &strategy_event, &strategy_context,
          &strategy_decision);
      if (strategy_status != NKB_STATUS_OK) {
        return strategy_status;
      }

      // Step 6: Record the decision produced by the strategy.
      auto &event_result = decisions[state.processed_events];
      const auto active_event = event_is_active(input_candle, config);
      record_decision(event_result, input_candle, point, strategy_decision,
                      active_event);

      // Step 7: Refresh the available cash flows and process them for this
      //         event.
      collect_available_cash_flows(cash_flows, /* cash_flow_count */
                                   state.cash_flow_processed.size(),
                                   input_candle.timestamp_micros, state);
      auto status =
          process_cash_flows_for_event(cash_flows, config, input_candle, state);
      if (status != NKB_STATUS_OK) {
        return status;
      }

      // Step 8: Skip order processing for events before the backtest start.
      if (input_candle.timestamp_micros < config.from_timestamp_micros) {
        ++state.processed_events;
        continue;
      }

      // Step 9: Compute the per-event capacity for partial-fill mode 1.
      EventCapacity capacity{};
      status = compute_event_capacity(config, point, capacity);
      if (status != NKB_STATUS_OK) {
        return status;
      }

      // Step 10: Process an already-open order for this event.
      const auto had_open_order = state.open_order_index >= 0;
      if (state.open_order_index >= 0) {
        status = process_open_order(config, input_candle, point, state,
                                    capacity.has_capacity, capacity.remaining,
                                    event_result);
        if (status != NKB_STATUS_OK) {
          return status;
        }
      }
      // Step 11: Process any new entry requested by the strategy.
      status = process_new_entry(config, input_candle, point, strategy_decision,
                                 active_event, had_open_order,
                                 state.open_order_index, state,
                                 capacity.remaining, capacity.has_capacity,
                                 event_result);
      if (status != NKB_STATUS_OK) {
        return status;
      }
      // Step 12: Advance the processed-event counter.
      ++state.processed_events;
    }
  }
  return NKB_STATUS_OK;
}

// === Result aggregation ====================================================

void update_decision_entry_status(
    NkbBacktestRuntimeDecision &entry_decision,
    const NkbBacktestRuntimeOrder &order) {
  // Step 1: Derive the filled entry quantity and entry flags.
  const auto filled_entry = std::max(
      0.0, order.requested_position_size - order.remaining_entry_quantity -
               order.cancelled_entry_quantity);
  const bool entry_pending = order.remaining_entry_quantity > quantity_epsilon;
  const bool entry_cancelled =
      order.cancelled_entry_quantity > quantity_epsilon;
  const bool entry_partial = filled_entry > 0.0;
  // Step 2: Store the derived entry status on the originating decision record.
  entry_decision.entry_status =
      compute_entry_status(entry_pending, entry_partial, entry_cancelled);
}

std::int32_t aggregate_runtime_state(
    const NkbBacktestRuntimeConfig &config, RuntimeState &state,
    NkbBacktestRuntimeDecision *decisions, NkbBacktestRuntimeResult &result) {
  // Step 1: Aggregate scalar results.
  result.initial_capital = config.initial_capital;
  result.ending_capital = state.capital;
  result.total_cash_flows = state.total_cash_flow_amount;
  result.processed_event_count = state.processed_events;
  result.order_count = state.runtime_orders.size();
  result.fill_count = state.runtime_fills.size();
  result.cash_flow_count = state.runtime_cash_flows.size();
  // Step 2: Accumulate PnL and trade-cost totals and update entry statuses.
  for (const auto &order : state.runtime_orders) {
    result.gross_realized_profit_loss += order.value.gross_realized_profit_loss;
    result.realized_profit_loss += order.value.realized_profit_loss;
    result.total_trade_costs +=
        std::accumulate(std::begin(order.value.trade_cost_totals),
                        std::end(order.value.trade_cost_totals), 0.0);
    update_decision_entry_status(decisions[order.value.entry_decision_index],
                                 order.value);
  }
  // Step 3: Reject non-finite aggregate results.
  if (!std::isfinite(result.gross_realized_profit_loss) ||
      !std::isfinite(result.realized_profit_loss) ||
      !std::isfinite(result.total_trade_costs)) {
    return NKB_STATUS_OVERFLOW;
  }
  return NKB_STATUS_OK;
}

void copy_runtime_state_to_output(RuntimeState &state,
                                  NkbBacktestRuntimeOrder *orders,
                                  NkbBacktestRuntimeFill *fills,
                                  NkbBacktestRuntimeCashFlow *cash_flow_events) {
  // Step 1: Copy order views into the output, first projecting pending-exit
  //         fields into the ABI view.
  for (std::size_t index = 0; index < state.runtime_orders.size(); ++index) {
    state.runtime_orders[index].value.pending_exit_reason =
        state.runtime_orders[index].pending_exit_reason;
    state.runtime_orders[index].value.pending_exit_quantity =
        state.runtime_orders[index].pending_exit_quantity;
    orders[index] = state.runtime_orders[index].value;
  }
  // Step 2: Copy fills and cash-flow events into the output buffers.
  std::copy(state.runtime_fills.begin(), state.runtime_fills.end(), fills);
  std::copy(state.runtime_cash_flows.begin(), state.runtime_cash_flows.end(),
            cash_flow_events);
}

} // namespace

// === Entrypoint ============================================================

std::int32_t run_backtest(
    const NkbBacktestInputCandle *candles, uint64_t candle_count,
    const NkbBacktestRuntimeConfig *config,
    const NkbBacktestCashFlow *cash_flows, uint64_t cash_flow_count,
    NkbStrategyState *strategy_state, NkbBacktestRuntimeDecision *decisions,
    uint64_t decision_capacity, NkbBacktestRuntimeOrder *orders,
    uint64_t order_capacity, NkbBacktestRuntimeFill *fills,
    uint64_t fill_capacity, NkbBacktestRuntimeCashFlow *cash_flow_events,
    uint64_t cash_flow_event_capacity, NkbBacktestRuntimeResult *output) {
  // ── Phase 1: VALIDATE ──
  // Step 1: Reject null pointers and missing required buffers.
  if (config == nullptr || strategy_state == nullptr || output == nullptr ||
      (candle_count > 0 && (candles == nullptr || decisions == nullptr ||
                            orders == nullptr || fills == nullptr)) ||
      (cash_flow_count > 0 && cash_flows == nullptr)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  // Step 2: Guard against overflow when computing derived capacities.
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
  // Step 3: Validate the required capacities of the output buffers.
  const auto fill_capacity_required =
      config->partial_fill_enabled != 0 ? event_capacity * 2 : candle_count * 2;
  if (decision_capacity < event_capacity || order_capacity < candle_count ||
      fill_capacity < fill_capacity_required ||
      (cash_flow_count > 0 && (cash_flow_events == nullptr ||
                               cash_flow_event_capacity < cash_flow_count))) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  // Step 4: Validate the configuration, candle series, and cash-flow series.
  if (!valid_config(*config)) {
    return NKB_STATUS_INVALID_VALUE;
  }
  if (auto status = validate_candle_series(candles, candle_count);
      status != NKB_STATUS_OK) {
    return status;
  }
  if (auto status = validate_cash_flow_series(cash_flows, cash_flow_count);
      status != NKB_STATUS_OK) {
    return status;
  }

  try {
    // ── Phase 2: PREPARE ──
    // Step 1: Initialize the runtime state (capital, random seed, cursors).
    RuntimeState state;
    initialize_runtime_state(state, *config, event_capacity, cash_flow_count);
    // Step 2: Build the cash-flow order sorted by availability.
    state.cash_flow_order =
        sort_cash_flows_by_availability(cash_flows, cash_flow_count);

    // ── Phase 3: EXECUTE ──
    // Step 1: Run the main event loop.
    if (auto status = execute_event_loop(candles, candle_count, *config,
                                         cash_flows, *strategy_state, decisions,
                                         state);
        status != NKB_STATUS_OK) {
      return status;
    }

    // ── Phase 4: OUTPUT ──
    // Step 1: Aggregate the runtime state into the result struct.
    NkbBacktestRuntimeResult result{};
    if (auto status = aggregate_runtime_state(*config, state, decisions, result);
        status != NKB_STATUS_OK) {
      return status;
    }
    // Step 2: Copy the runtime orders, fills, and cash-flow events out.
    copy_runtime_state_to_output(state, orders, fills, cash_flow_events);
    // Step 3: Emit the final result to the caller.
    *output = result;
    return NKB_STATUS_OK;
  } catch (...) {
    // Step 1: Translate any unexpected exception into an internal error.
    return NKB_STATUS_INTERNAL_ERROR;
  }
}

} // namespace nikaido::backtest