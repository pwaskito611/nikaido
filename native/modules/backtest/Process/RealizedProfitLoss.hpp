#ifndef NIKAIDO_BACKTEST_REALIZED_PROFIT_LOSS_HPP
#define NIKAIDO_BACKTEST_REALIZED_PROFIT_LOSS_HPP

#include "nikaido_native.h"

#include <expected>

namespace nikaido::backtest {

enum class RealizedProfitLossError {
  invalid_input,
  overflow,
};

std::expected<double, RealizedProfitLossError>
realized_profit_loss(const NkbBacktestProfitLossInput &input) noexcept;

} // namespace nikaido::backtest

#endif
