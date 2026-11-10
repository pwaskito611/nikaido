#ifndef NIKAIDO_BACKTEST_CAPITAL_ACCOUNTING_HPP
#define NIKAIDO_BACKTEST_CAPITAL_ACCOUNTING_HPP

#include <cstdint>

namespace nikaido::backtest {

std::int32_t apply_capital_adjustments(double current_capital,
                                       const double *adjustments,
                                       std::uint64_t adjustment_count,
                                       double &output_capital) noexcept;

} // namespace nikaido::backtest

#endif
