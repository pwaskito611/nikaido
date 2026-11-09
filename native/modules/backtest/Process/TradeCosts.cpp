#include "TradeCosts.hpp"

#include "nikaido_native.h"

#include <cmath>

namespace nikaido::backtest {
namespace {

constexpr std::uint64_t max_items = 100'000'000;

} // namespace

std::int32_t trade_costs(const double *rates, const std::int32_t *methods,
                         const std::int32_t *enabled,
                         const std::int32_t *charge_order,
                         std::uint64_t component_count, double quantity,
                         double value_basis, double *output_costs) noexcept {
  if ((component_count > 0 &&
       (rates == nullptr || methods == nullptr || enabled == nullptr ||
        charge_order == nullptr || output_costs == nullptr)) ||
      component_count > max_items || !std::isfinite(quantity) ||
      quantity < 0.0 || !std::isfinite(value_basis) || value_basis < 0.0) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  for (std::uint64_t index = 0; index < component_count; ++index) {
    const auto rate = rates[index];
    const auto method = methods[index];
    if (!std::isfinite(rate) || rate < 0.0 || method < 0 || method > 3) {
      return NKB_STATUS_INVALID_VALUE;
    }
    if (enabled[index] == 0 || (method == 0 && charge_order[index] == 0)) {
      output_costs[index] = 0.0;
      continue;
    }

    const auto cost = method == 0   ? rate
                      : method == 1 ? value_basis * rate / 100.0
                      : method == 2 ? quantity * rate
                                    : value_basis * rate / 100.0;
    if (!std::isfinite(cost) || cost < 0.0) {
      return NKB_STATUS_OVERFLOW;
    }
    output_costs[index] = cost;
  }
  return NKB_STATUS_OK;
}

} // namespace nikaido::backtest
