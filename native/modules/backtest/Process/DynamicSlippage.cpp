#include "DynamicSlippage.hpp"

#include "nikaido_native.h"

#include <algorithm>
#include <cmath>

namespace nikaido::backtest {

std::expected<double, DynamicSlippageError>
dynamic_slippage_pips(const NkbDynamicSlippageInput &input) noexcept {
  if (!std::isfinite(input.filled_quantity) || input.filled_quantity <= 0.0 ||
      !std::isfinite(input.pip_size) || input.pip_size <= 0.0 ||
      !std::isfinite(input.base_slippage) || input.base_slippage < 0.0 ||
      !std::isfinite(input.volatility_factor) ||
      input.volatility_factor < 0.0 ||
      !std::isfinite(input.volume_impact_factor) ||
      input.volume_impact_factor < 0.0 || !std::isfinite(input.spread_factor) ||
      input.spread_factor < 0.0 || !std::isfinite(input.maximum_slippage) ||
      input.maximum_slippage < 0.0 ||
      (input.is_entry != 0 && input.is_entry != 1)) {
    return std::unexpected(DynamicSlippageError::invalid_input);
  }

  double volatility_pips = 0.0;
  if (input.volatility_factor > 0.0) {
    if (!std::isfinite(input.source_high) || !std::isfinite(input.source_low) ||
        input.source_high < input.source_low) {
      return std::unexpected(DynamicSlippageError::invalid_candle_range);
    }
    volatility_pips = (input.source_high - input.source_low) / input.pip_size;
  }

  double volume_impact_pips = 0.0;
  if (input.volume_impact_factor > 0.0) {
    if (input.volume_type == 2) {
      return std::unexpected(DynamicSlippageError::unsupported_volume);
    }
    if (input.volume_type != 1 || !std::isfinite(input.volume) ||
        input.volume <= 0.0) {
      return std::unexpected(DynamicSlippageError::invalid_volume);
    }
    volume_impact_pips = std::sqrt(input.filled_quantity / input.volume);
  }

  double spread_pips = 0.0;
  if (input.spread_factor > 0.0) {
    const auto bid = input.is_entry != 0 ? input.bid_open : input.bid_close;
    const auto ask = input.is_entry != 0 ? input.ask_open : input.ask_close;
    if (!std::isfinite(bid) || !std::isfinite(ask) || ask < bid) {
      return std::unexpected(DynamicSlippageError::invalid_spread);
    }
    spread_pips = (ask - bid) / input.pip_size;
  }

  const auto slippage = input.base_slippage +
                        input.volatility_factor * volatility_pips +
                        input.volume_impact_factor * volume_impact_pips +
                        input.spread_factor * spread_pips;
  if (!std::isfinite(slippage)) {
    return std::unexpected(DynamicSlippageError::overflow);
  }
  return std::min(slippage, input.maximum_slippage);
}

} // namespace nikaido::backtest
