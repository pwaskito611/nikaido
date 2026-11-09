#ifndef NIKAIDO_BACKTEST_TRADE_COSTS_HPP
#define NIKAIDO_BACKTEST_TRADE_COSTS_HPP

#include <cstdint>

namespace nikaido::backtest {

std::int32_t trade_costs(const double *rates, const std::int32_t *methods,
                         const std::int32_t *enabled,
                         const std::int32_t *charge_order,
                         std::uint64_t component_count, double quantity,
                         double value_basis, double *output_costs) noexcept;

} // namespace nikaido::backtest

#endif
