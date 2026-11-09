#include "SlippagePrice.hpp"

#include <cmath>

namespace nikaido::backtest {

std::expected<double, SlippagePriceError>
apply_slippage(const NkbBacktestSlippageInput &input) noexcept {
  if (!std::isfinite(input.reference_price) || input.reference_price <= 0.0 ||
      !std::isfinite(input.slippage_pips) || input.slippage_pips < 0.0 ||
      !std::isfinite(input.pip_size) || input.pip_size <= 0.0 ||
      (input.is_buy != 0 && input.is_buy != 1)) {
    return std::unexpected(SlippagePriceError::invalid_input);
  }

  const auto direction = input.is_buy != 0 ? 1.0 : -1.0;
  const auto signed_slippage = direction * input.slippage_pips * input.pip_size;
  const auto execution_price = input.reference_price + signed_slippage;
  if (!std::isfinite(execution_price) || execution_price <= 0.0) {
    return std::unexpected(SlippagePriceError::invalid_execution_price);
  }
  return execution_price;
}

} // namespace nikaido::backtest
