#ifndef NIKAIDO_BACKTEST_CASH_FLOW_ELIGIBILITY_HPP
#define NIKAIDO_BACKTEST_CASH_FLOW_ELIGIBILITY_HPP

#include "nikaido_native.h"

#include <cstdint>

namespace nikaido::backtest {

std::int32_t
evaluate_cash_flow(const NkbBacktestCashFlowEligibilityInput &input,
                   NkbBacktestCashFlowEligibilityResult &output) noexcept;

} // namespace nikaido::backtest

#endif
