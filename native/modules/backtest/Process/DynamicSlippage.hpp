#ifndef NIKAIDO_BACKTEST_DYNAMIC_SLIPPAGE_HPP
#define NIKAIDO_BACKTEST_DYNAMIC_SLIPPAGE_HPP

#include "modules/backtest/Domain/BacktestTypes.hpp"
#include "nikaido_native.h"

#include <cstdint>
#include <expected>

namespace nikaido::backtest {

enum class DynamicSlippageError : std::int32_t {
  invalid_input = 1,
  invalid_candle_range = 2,
  invalid_volume = 3,
  invalid_spread = 4,
  unsupported_volume = 5,
  overflow = 6,
};

std::expected<double, DynamicSlippageError>
dynamic_slippage_pips(const NkbDynamicSlippageInput &input) noexcept;

} // namespace nikaido::backtest

#endif
