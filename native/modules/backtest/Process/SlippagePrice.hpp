#ifndef NIKAIDO_BACKTEST_SLIPPAGE_PRICE_HPP
#define NIKAIDO_BACKTEST_SLIPPAGE_PRICE_HPP

#include "nikaido_native.h"

#include <expected>

namespace nikaido::backtest {

enum class SlippagePriceError {
  invalid_input,
  invalid_execution_price,
};

std::expected<double, SlippagePriceError>
apply_slippage(const NkbBacktestSlippageInput &input) noexcept;

} // namespace nikaido::backtest

#endif
