#ifndef NIKAIDO_BACKTEST_TRADE_COSTS_HPP
#define NIKAIDO_BACKTEST_TRADE_COSTS_HPP

#include <cstdint>

namespace nikaido::backtest {

std::int32_t trade_costs(const double *rates, const std::int32_t *methods,
                         const std::int32_t *enabled,
                         const std::int32_t *charge_order,
                         std::uint64_t component_count, double quantity,
                         double value_basis, double *output_costs) noexcept;

std::int32_t backtest_transaction_costs(
    const double *rates, const std::int32_t *methods,
    const std::int32_t *enabled, const std::int32_t *applies_to,
    const std::int32_t *already_charged, std::uint64_t component_count,
    std::int32_t side, double position_quantity, double quantity_multiplier,
    double execution_price,
    double *output_costs, std::int32_t *output_applies,
    std::int32_t *output_newly_charged) noexcept;

} // namespace nikaido::backtest

#endif
