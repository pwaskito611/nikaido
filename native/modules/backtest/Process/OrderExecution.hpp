#ifndef NIKAIDO_BACKTEST_ORDER_EXECUTION_HPP
#define NIKAIDO_BACKTEST_ORDER_EXECUTION_HPP

#include "modules/backtest/Domain/BacktestTypes.hpp"
#include "nikaido_native.h"

#include <expected>

namespace nikaido::backtest {

std::expected<NkbBacktestExitResult, OrderExecutionError>
resolve_exit(const NkbBacktestExitInput &input);

} // namespace nikaido::backtest

#endif
