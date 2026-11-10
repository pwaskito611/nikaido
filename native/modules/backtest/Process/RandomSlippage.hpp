#ifndef NIKAIDO_BACKTEST_RANDOM_SLIPPAGE_HPP
#define NIKAIDO_BACKTEST_RANDOM_SLIPPAGE_HPP

#include "nikaido_native.h"

#include <expected>

namespace nikaido::backtest {

enum class RandomSlippageError {
  invalid_input,
  overflow,
};

std::expected<double, RandomSlippageError> sample_random_slippage(
    const NkbBacktestRandomSlippageInput &input) noexcept;

} // namespace nikaido::backtest

#endif