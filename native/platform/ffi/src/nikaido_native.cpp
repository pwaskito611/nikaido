#include "nikaido_native.h"

#include "modules/backtest/Process/CandleCapacity.hpp"
#include "modules/backtest/Process/DynamicSlippage.hpp"
#include "modules/backtest/Process/EntryPreparation.hpp"
#include "modules/backtest/Process/IntrabarSimulation.hpp"
#include "modules/backtest/Process/OrderExecution.hpp"
#include "modules/backtest/Process/PartialFill.hpp"
#include "modules/backtest/Process/PortfolioEventOrdering.hpp"
#include "modules/backtest/Process/RealizedProfitLoss.hpp"
#include "modules/backtest/Process/SlippagePrice.hpp"
#include "modules/backtest/Process/TradeCosts.hpp"
#include "modules/evaluation/Process/MonteCarlo.hpp"

#include <optional>

extern "C" {

uint32_t nkb_abi_version(void) { return 10; }

int32_t nkb_build_intrabar(const NkbCandle *candles, uint64_t candle_count,
                           NkbIntrabarPoint *output, uint64_t output_capacity) {
  return nikaido::backtest::build_intrabar(candles, candle_count, output,
                                           output_capacity);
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

} // extern "C"
