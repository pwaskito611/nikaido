#ifndef NIKAIDO_BACKTEST_CASH_FLOW_AMOUNT_HPP
#define NIKAIDO_BACKTEST_CASH_FLOW_AMOUNT_HPP

#include "nikaido_native.h"

#include <expected>

namespace nikaido::backtest {

enum class CashFlowAmountError {
  invalid_input,
  overflow,
};

std::expected<double, CashFlowAmountError>
cash_flow_amount(const NkbBacktestCashFlowInput &input) noexcept;

} // namespace nikaido::backtest

#endif
