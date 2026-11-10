#ifndef NIKAIDO_BACKTEST_TRADE_COST_TOTALS_HPP
#define NIKAIDO_BACKTEST_TRADE_COST_TOTALS_HPP

#include <cstdint>

namespace nikaido::backtest {

std::int32_t accumulate_trade_cost_totals(const double *current_totals,
                                          const double *costs,
                                          std::uint64_t cost_count,
                                          double *output_totals) noexcept;

} // namespace nikaido::backtest

#endif
