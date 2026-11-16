#include "nikaido_native.h"
#include "platform/strategy/StrategyPlugin.hpp"

#include "modules/backtest/Process/BacktestRuntime.hpp"
#include "modules/backtest/Process/CandleCapacity.hpp"
#include "modules/backtest/Process/CapitalAccounting.hpp"
#include "modules/backtest/Process/CashFlowAmount.hpp"
#include "modules/backtest/Process/CashFlowEligibility.hpp"
#include "modules/backtest/Process/DynamicSlippage.hpp"
#include "modules/backtest/Process/EntryFillAccounting.hpp"
#include "modules/backtest/Process/EntryNotionalDays.hpp"
#include "modules/backtest/Process/EntryPreparation.hpp"
#include "modules/backtest/Process/ExcursionExtremes.hpp"
#include "modules/backtest/Process/ExitFillAccounting.hpp"
#include "modules/backtest/Process/IntrabarSimulation.hpp"
#include "modules/backtest/Process/OrderExecution.hpp"
#include "modules/backtest/Process/PartialFill.hpp"
#include "modules/backtest/Process/PortfolioEventOrdering.hpp"
#include "modules/backtest/Process/RandomSlippage.hpp"
#include "modules/backtest/Process/RealizedProfitLoss.hpp"
#include "modules/backtest/Process/SlippagePrice.hpp"
#include "modules/backtest/Process/TradeCostTotals.hpp"
#include "modules/backtest/Process/TradeCosts.hpp"
#include "modules/evaluation/Process/MonteCarlo.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <vector>

extern "C" {

uint32_t nkb_abi_version(void) { return 35; }

void nkb_strategy_state_init(NkbStrategyState *state) {
  if (state == nullptr) {
    return;
  }
  try {
    loaded_strategy_plugin().initialize_state(state);
  } catch (const std::exception &error) {
    std::fprintf(stderr, "Native strategy initialization failed: %s\n",
                 error.what());
    *state = {};
  }
}

int32_t
nkb_strategy_state_load(NkbStrategyState *state, int32_t has_completed_fast,
                        double completed_fast, int32_t has_completed_slow,
                        double completed_slow, const double *completed_closes,
                        uint64_t completed_close_count,
                        int32_t history_initialized, int32_t pending_signal,
                        const char *open_candle_timestamp,
                        const char *last_processed_close_timestamp) {
  try {
    return loaded_strategy_plugin().load_state(
        state, has_completed_fast, completed_fast, has_completed_slow,
        completed_slow, completed_closes, completed_close_count,
        history_initialized, pending_signal, open_candle_timestamp,
        last_processed_close_timestamp);
  } catch (const std::exception &error) {
    std::fprintf(stderr, "Native strategy state restoration failed: %s\n",
                 error.what());
    return NKB_STATUS_INTERNAL_ERROR;
  }
}

int32_t
nkb_strategy_step(NkbStrategyState *state, int32_t phase, const char *timestamp,
                  double current_price, double current_bid, double current_ask,
                  int32_t has_previous_candle, double previous_low,
                  double previous_high, double previous_bid_low,
                  double previous_ask_high, const double *previous_closes,
                  uint64_t previous_close_count, double current_capital,
                  double pnl_per_price_unit, NkbStrategyDecision *output) {
  const NkbStrategyEvent event{
      phase,
      timestamp,
      current_price,
      current_bid,
      current_ask,
      has_previous_candle,
      previous_low,
      previous_high,
      previous_bid_low,
      previous_ask_high,
      previous_closes,
      previous_close_count,
  };
  const NkbStrategyContext context{
      .current_capital = current_capital,
      .pnl_per_price_unit = pnl_per_price_unit,
  };
  return nkb_strategy_step_v2(state, &event, &context, output);
}

int32_t nkb_strategy_step_v2(NkbStrategyState *state,
                             const NkbStrategyEvent *event,
                             const NkbStrategyContext *context,
                             NkbStrategyDecision *output) {
  try {
    return loaded_strategy_plugin().evaluate(state, event, context, output);
  } catch (const std::exception &error) {
    std::fprintf(stderr, "Native strategy evaluation failed: %s\n",
                 error.what());
    return NKB_STATUS_INTERNAL_ERROR;
  }
}

int32_t nkb_backtest_run_v1(
    const NkbBacktestInputCandle *candles, uint64_t candle_count,
    const NkbBacktestRuntimeConfig *config,
    const NkbBacktestCashFlow *cash_flows, uint64_t cash_flow_count,
    NkbStrategyState *strategy_state, NkbBacktestRuntimeDecision *decisions,
    uint64_t decision_capacity, NkbBacktestRuntimeOrder *orders,
    uint64_t order_capacity, NkbBacktestRuntimeFill *fills,
    uint64_t fill_capacity, NkbBacktestRuntimeCashFlow *cash_flow_events,
    uint64_t cash_flow_event_capacity, NkbBacktestRuntimeResult *output) {
  return nikaido::backtest::run_backtest(
      candles, candle_count, config, cash_flows, cash_flow_count,
      strategy_state, decisions, decision_capacity, orders, order_capacity,
      fills, fill_capacity, cash_flow_events, cash_flow_event_capacity, output);
}

int32_t nkb_build_intrabar(const NkbCandle *candles, uint64_t candle_count,
                           NkbIntrabarPoint *output, uint64_t output_capacity) {
  return nikaido::backtest::build_intrabar(candles, candle_count, output,
                                           output_capacity);
}

int32_t nkb_backtest_prepare_strategy(
    NkbStrategyState *state, int32_t has_previous_candle,
    const NkbCandle *previous_candle, const NkbBacktestInputCandle *input,
    uint64_t candle_count, double current_capital, double pnl_per_price_unit,
    NkbStrategyDecision *output, uint64_t output_capacity) {
  if (state == nullptr ||
      (has_previous_candle != 0 && has_previous_candle != 1) ||
      (has_previous_candle != 0 && previous_candle == nullptr) ||
      (has_previous_candle == 0 && previous_candle != nullptr) ||
      (candle_count > 0 && (input == nullptr || output == nullptr))) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  if (candle_count > std::numeric_limits<std::uint64_t>::max() / 7 ||
      candle_count > std::numeric_limits<std::size_t>::max()) {
    return NKB_STATUS_OVERFLOW;
  }
  if (output_capacity < candle_count * 7) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  if (!std::isfinite(current_capital) || current_capital <= 0.0 ||
      !std::isfinite(pnl_per_price_unit) || pnl_per_price_unit <= 0.0) {
    return NKB_STATUS_INVALID_VALUE;
  }

  try {
    std::vector<NkbCandle> candles;
    candles.reserve(static_cast<std::size_t>(candle_count));
    for (std::uint64_t index = 0; index < candle_count; ++index) {
      if (std::memchr(input[index].timestamp, '\0',
                      sizeof(input[index].timestamp)) == nullptr) {
        return NKB_STATUS_INVALID_ARGUMENT;
      }
      candles.push_back(input[index].candle);
    }

    std::vector<NkbIntrabarPoint> points(
        static_cast<std::size_t>(candle_count * 7));
    const auto intrabar_status = nkb_build_intrabar(
        candles.data(), candle_count, points.data(), points.size());
    if (intrabar_status != NKB_STATUS_OK) {
      return intrabar_status;
    }

    for (std::uint64_t candle_index = 0; candle_index < candle_count;
         ++candle_index) {
      const auto &current = input[candle_index];
      const auto has_previous =
          candle_index > 0 || has_previous_candle != 0 ? 1 : 0;
      const NkbCandle *previous =
          candle_index > 0 ? &candles[candle_index - 1] : previous_candle;

      for (std::uint64_t phase_index = 0; phase_index < 7; ++phase_index) {
        const auto output_index = candle_index * 7 + phase_index;
        const auto &point = points[output_index];
        NkbStrategyDecision decision{};
        const auto status = nkb_strategy_step(
            state, point.phase, current.timestamp, point.mid, point.bid,
            point.ask, has_previous, previous == nullptr ? 0.0 : previous->low,
            previous == nullptr ? 0.0 : previous->high,
            previous == nullptr ? 0.0 : previous->bid_low,
            previous == nullptr ? 0.0 : previous->ask_high, nullptr, 0,
            current_capital, pnl_per_price_unit, &decision);
        if (status != NKB_STATUS_OK) {
          return status;
        }
        output[output_index] = decision;
      }
    }
    return NKB_STATUS_OK;
  } catch (...) {
    return NKB_STATUS_INTERNAL_ERROR;
  }
}

int32_t nkb_monte_carlo(const double *profit_loss,
                        const double *capital_at_open, uint64_t trade_count,
                        uint64_t simulation_count,
                        uint64_t trades_per_simulation, int32_t method,
                        int32_t risk_model, double initial_capital,
                        uint32_t random_seed, NkbMonteCarloResult *output) {
  try {
    return nikaido::evaluation::monte_carlo(
        profit_loss, capital_at_open, trade_count, simulation_count,
        trades_per_simulation, method, risk_model, initial_capital, random_seed,
        output);
  } catch (...) {
    return NKB_STATUS_INTERNAL_ERROR;
  }
}

int32_t nkb_fill_quantity(double requested_quantity, double remaining_quantity,
                          double capacity, double fill_ratio,
                          int32_t use_capacity, double *output_quantity) {
  if (output_quantity == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  return nikaido::backtest::fill_quantity(
      requested_quantity, remaining_quantity, capacity, fill_ratio,
      use_capacity != 0, *output_quantity);
}

int32_t nkb_backtest_candle_capacity(int32_t has_volume, double volume,
                                     int32_t volume_type,
                                     double max_participation_rate,
                                     double *output_capacity) {
  if (output_capacity == nullptr || (has_volume != 0 && has_volume != 1)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  const auto type =
      static_cast<nikaido::backtest::CandleVolumeType>(volume_type);
  const auto result = nikaido::backtest::candle_capacity(
      has_volume != 0 ? std::optional<double>{volume} : std::nullopt, type,
      max_participation_rate);
  if (!result) {
    switch (result.error()) {
    case nikaido::backtest::CandleCapacityError::invalid_volume:
      return NKB_STATUS_INVALID_VALUE;
    case nikaido::backtest::CandleCapacityError::invalid_participation_rate:
      return NKB_STATUS_INVALID_ARGUMENT;
    case nikaido::backtest::CandleCapacityError::unsupported_volume_type:
      return NKB_STATUS_UNSUPPORTED_VALUE;
    case nikaido::backtest::CandleCapacityError::overflow:
      return NKB_STATUS_OVERFLOW;
    }
    return NKB_STATUS_INTERNAL_ERROR;
  }

  *output_capacity = *result;
  return NKB_STATUS_OK;
}

int32_t nkb_trade_costs(const double *rates, const int32_t *methods,
                        const int32_t *enabled, const int32_t *charge_order,
                        uint64_t component_count, double quantity,
                        double value_basis, double *output_costs) {
  return nikaido::backtest::trade_costs(rates, methods, enabled, charge_order,
                                        component_count, quantity, value_basis,
                                        output_costs);
}

int32_t nkb_backtest_transaction_costs(
    const double *rates, const int32_t *methods, const int32_t *enabled,
    const int32_t *applies_to, const int32_t *already_charged,
    uint64_t component_count, int32_t side, double position_quantity,
    double quantity_multiplier, double execution_price, double *output_costs,
    int32_t *output_applies, int32_t *output_newly_charged) {
  return nikaido::backtest::backtest_transaction_costs(
      rates, methods, enabled, applies_to, already_charged, component_count,
      side, position_quantity, quantity_multiplier, execution_price,
      output_costs, output_applies, output_newly_charged);
}

int32_t nkb_sort_portfolio_events(const NkbPortfolioSortEvent *events,
                                  uint64_t event_count,
                                  uint64_t *sorted_indices,
                                  int32_t portfolio_ordering) {
  return nikaido::backtest::sort_portfolio_events(
      events, event_count, sorted_indices, portfolio_ordering != 0);
}

int32_t nkb_backtest_resolve_exit(const NkbBacktestExitInput *input,
                                  NkbBacktestExitResult *output) {
  if (input == nullptr || output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::resolve_exit(*input);
  if (!result) {
    return result.error() ==
                   nikaido::backtest::OrderExecutionError::invalid_argument
               ? NKB_STATUS_INVALID_ARGUMENT
               : NKB_STATUS_INVALID_VALUE;
  }
  *output = *result;
  return NKB_STATUS_OK;
}

int32_t nkb_backtest_resolve_order_exit(const NkbBacktestExitInput *input,
                                        int32_t has_open_position,
                                        int32_t strategy_close_requested,
                                        NkbBacktestExitResult *output) {
  if (input == nullptr || output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::resolve_order_exit(
      *input, has_open_position, strategy_close_requested);
  if (!result) {
    return result.error() ==
                   nikaido::backtest::OrderExecutionError::invalid_argument
               ? NKB_STATUS_INVALID_ARGUMENT
               : NKB_STATUS_INVALID_VALUE;
  }
  *output = *result;
  return NKB_STATUS_OK;
}

int32_t
nkb_backtest_resolve_limit_entry(const NkbBacktestLimitEntryInput *input,
                                 NkbBacktestLimitEntryResult *output) {
  if (input == nullptr || output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::resolve_limit_entry(*input);
  if (!result) {
    return result.error() ==
                   nikaido::backtest::OrderExecutionError::invalid_argument
               ? NKB_STATUS_INVALID_ARGUMENT
               : NKB_STATUS_INVALID_VALUE;
  }
  *output = *result;
  return NKB_STATUS_OK;
}

int32_t
nkb_backtest_limit_execution_price(const NkbBacktestLimitExecutionInput *input,
                                   NkbBacktestLimitExecutionResult *output) {
  if (input == nullptr || output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::limit_execution_price(*input);
  if (!result) {
    return result.error() ==
                   nikaido::backtest::OrderExecutionError::invalid_argument
               ? NKB_STATUS_INVALID_ARGUMENT
               : NKB_STATUS_INVALID_VALUE;
  }
  *output = *result;
  return NKB_STATUS_OK;
}

int32_t nkb_backtest_observe_intrabar_price(
    int32_t phase, int32_t is_ask, const double *generic_prices,
    const double *bid_prices, const double *ask_prices,
    NkbBacktestObservedPriceResult *output) {
  if (generic_prices == nullptr || bid_prices == nullptr ||
      ask_prices == nullptr || output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::observe_intrabar_price(
      phase, is_ask, std::span<const double>{generic_prices, 7},
      std::span<const double>{bid_prices, 7},
      std::span<const double>{ask_prices, 7});
  if (!result) {
    return result.error() ==
                   nikaido::backtest::OrderExecutionError::invalid_argument
               ? NKB_STATUS_INVALID_ARGUMENT
               : NKB_STATUS_INVALID_VALUE;
  }
  *output = *result;
  return NKB_STATUS_OK;
}

int32_t nkb_backtest_prepare_entry(const NkbBacktestEntryInput *input,
                                   NkbBacktestEntryResult *output) {
  if (input == nullptr || output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::prepare_entry(*input);
  if (!result) {
    return NKB_STATUS_INVALID_VALUE;
  }
  *output = *result;
  return NKB_STATUS_OK;
}

int32_t nkb_backtest_check_margin(const NkbBacktestMarginInput *input,
                                  NkbBacktestMarginResult *output) {
  if (input == nullptr || output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::check_initial_margin(*input);
  if (!result) {
    return NKB_STATUS_INVALID_VALUE;
  }
  *output = *result;
  return NKB_STATUS_OK;
}

int32_t nkb_backtest_record_entry_fill(const NkbBacktestEntryFillInput *input,
                                       NkbBacktestEntryFillResult *output) {
  if (input == nullptr || output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::record_entry_fill(*input);
  if (!result) {
    return NKB_STATUS_INVALID_VALUE;
  }
  *output = *result;
  return NKB_STATUS_OK;
}

int32_t
nkb_backtest_update_excursion_extremes(const NkbBacktestExcursionInput *input,
                                       NkbBacktestExcursionResult *output) {
  if (input == nullptr || output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  return nikaido::backtest::update_excursion_extremes(*input, *output);
}

int32_t nkb_backtest_record_exit_fill(const NkbBacktestExitFillInput *input,
                                      const double *trade_costs,
                                      uint64_t trade_cost_count,
                                      NkbBacktestExitFillResult *output) {
  if (input == nullptr || output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::record_exit_fill(*input, trade_costs,
                                                          trade_cost_count);
  if (!result) {
    return result.error() ==
                   nikaido::backtest::ExitFillAccountingError::overflow
               ? NKB_STATUS_OVERFLOW
               : NKB_STATUS_INVALID_VALUE;
  }
  *output = *result;
  return NKB_STATUS_OK;
}

int32_t nkb_backtest_apply_capital_adjustments(double current_capital,
                                               const double *adjustments,
                                               uint64_t adjustment_count,
                                               double *output_capital) {
  if (output_capital == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  return nikaido::backtest::apply_capital_adjustments(
      current_capital, adjustments, adjustment_count, *output_capital);
}

int32_t nkb_backtest_accumulate_cost_totals(const double *current_totals,
                                            const double *costs,
                                            uint64_t cost_count,
                                            double *output_totals) {
  return nikaido::backtest::accumulate_trade_cost_totals(
      current_totals, costs, cost_count, output_totals);
}

int32_t nkb_backtest_dynamic_slippage(const NkbDynamicSlippageInput *input,
                                      double *output_slippage_pips) {
  if (input == nullptr || output_slippage_pips == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::dynamic_slippage_pips(*input);
  if (!result) {
    switch (result.error()) {
    case nikaido::backtest::DynamicSlippageError::invalid_input:
      return NKB_STATUS_INVALID_ARGUMENT;
    case nikaido::backtest::DynamicSlippageError::invalid_candle_range:
      return NKB_STATUS_INVALID_CANDLE_RANGE;
    case nikaido::backtest::DynamicSlippageError::invalid_volume:
      return NKB_STATUS_INVALID_TRADED_VOLUME;
    case nikaido::backtest::DynamicSlippageError::invalid_spread:
      return NKB_STATUS_INVALID_SPREAD;
    case nikaido::backtest::DynamicSlippageError::unsupported_volume:
      return NKB_STATUS_UNSUPPORTED_VALUE;
    case nikaido::backtest::DynamicSlippageError::overflow:
      return NKB_STATUS_OVERFLOW;
    }
    return NKB_STATUS_INTERNAL_ERROR;
  }

  *output_slippage_pips = *result;
  return NKB_STATUS_OK;
}

int32_t nkb_backtest_apply_slippage(const NkbBacktestSlippageInput *input,
                                    double *output_execution_price) {
  if (input == nullptr || output_execution_price == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::apply_slippage(*input);
  if (!result) {
    return result.error() ==
                   nikaido::backtest::SlippagePriceError::invalid_input
               ? NKB_STATUS_INVALID_VALUE
               : NKB_STATUS_INVALID_EXECUTION_PRICE;
  }
  *output_execution_price = *result;
  return NKB_STATUS_OK;
}

int32_t
nkb_backtest_sample_random_slippage(const NkbBacktestRandomSlippageInput *input,
                                    double *output_slippage_pips) {
  if (input == nullptr || output_slippage_pips == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::sample_random_slippage(*input);
  if (!result) {
    return result.error() ==
                   nikaido::backtest::RandomSlippageError::invalid_input
               ? NKB_STATUS_INVALID_VALUE
               : NKB_STATUS_OVERFLOW;
  }
  *output_slippage_pips = *result;
  return NKB_STATUS_OK;
}

int32_t
nkb_backtest_realized_profit_loss(const NkbBacktestProfitLossInput *input,
                                  double *output_profit_loss) {
  if (input == nullptr || output_profit_loss == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::realized_profit_loss(*input);
  if (!result) {
    return result.error() ==
                   nikaido::backtest::RealizedProfitLossError::invalid_input
               ? NKB_STATUS_INVALID_VALUE
               : NKB_STATUS_OVERFLOW;
  }
  *output_profit_loss = *result;
  return NKB_STATUS_OK;
}

int32_t nkb_backtest_cash_flow_amount(const NkbBacktestCashFlowInput *input,
                                      double *output_amount) {
  if (input == nullptr || output_amount == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto result = nikaido::backtest::cash_flow_amount(*input);
  if (!result) {
    return result.error() ==
                   nikaido::backtest::CashFlowAmountError::invalid_input
               ? NKB_STATUS_INVALID_VALUE
               : NKB_STATUS_OVERFLOW;
  }
  *output_amount = *result;
  return NKB_STATUS_OK;
}

int32_t nkb_backtest_evaluate_cash_flow(
    const NkbBacktestCashFlowEligibilityInput *input,
    NkbBacktestCashFlowEligibilityResult *output) {
  if (input == nullptr || output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  return nikaido::backtest::evaluate_cash_flow(*input, *output);
}

int32_t nkb_backtest_consume_entry_notional_days(
    const NkbBacktestEntryLot *entry_lots, uint64_t entry_lot_count,
    double exit_quantity, int64_t exit_timestamp, double *output_notional_days,
    double *output_consumed_quantities,
    NkbBacktestEntryLot *output_remaining_entry_lots) {
  if (entry_lot_count > std::numeric_limits<std::size_t>::max() ||
      (entry_lot_count > 0 &&
       (entry_lots == nullptr || output_consumed_quantities == nullptr ||
        output_remaining_entry_lots == nullptr)) ||
      output_notional_days == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  try {
    const auto lots =
        entry_lot_count == 0
            ? std::span<const NkbBacktestEntryLot>{}
            : std::span<const NkbBacktestEntryLot>{
                  entry_lots, static_cast<std::size_t>(entry_lot_count)};
    const auto result = nikaido::backtest::consume_entry_notional_days(
        lots, exit_quantity, exit_timestamp);
    if (!result) {
      switch (result.error()) {
      case nikaido::backtest::EntryNotionalDaysError::invalid_input:
        return NKB_STATUS_INVALID_VALUE;
      case nikaido::backtest::EntryNotionalDaysError::exit_precedes_entry:
        return NKB_STATUS_EXIT_PRECEDES_ENTRY;
      case nikaido::backtest::EntryNotionalDaysError::insufficient_entry_quantity:
        return NKB_STATUS_INSUFFICIENT_ENTRY_QUANTITY;
      case nikaido::backtest::EntryNotionalDaysError::overflow:
        return NKB_STATUS_OVERFLOW;
      }
      return NKB_STATUS_INTERNAL_ERROR;
    }

    *output_notional_days = result->notional_days;
    for (std::size_t index = 0; index < result->consumed_quantities.size();
         ++index) {
      output_consumed_quantities[index] = result->consumed_quantities[index];
      output_remaining_entry_lots[index] = result->remaining_entry_lots[index];
    }
    return NKB_STATUS_OK;
  } catch (...) {
    return NKB_STATUS_INTERNAL_ERROR;
  }
}

} // extern "C"
