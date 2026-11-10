#include "TradeCosts.hpp"

#include "nikaido_native.h"

#include <cmath>
#include <limits>
#include <vector>

namespace nikaido::backtest {
namespace {

constexpr std::uint64_t max_items = 100'000'000;

double percentage_cost(double value_basis, double rate) noexcept {
  if (rate > 1.0 &&
      value_basis > std::numeric_limits<double>::max() / rate) {
    return value_basis * (rate / 100.0);
  }
  return value_basis * rate / 100.0;
}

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
              : method == 1 ? percentage_cost(value_basis, rate)
              : method == 2 ? quantity * rate
                    : percentage_cost(value_basis, rate);
    if (!std::isfinite(cost) || cost < 0.0) {
      return NKB_STATUS_OVERFLOW;
    }
    output_costs[index] = cost;
  }
  return NKB_STATUS_OK;
}

std::int32_t backtest_transaction_costs(
    const double *rates, const std::int32_t *methods,
    const std::int32_t *enabled, const std::int32_t *applies_to,
    const std::int32_t *already_charged, std::uint64_t component_count,
    std::int32_t side, double position_quantity, double quantity_multiplier,
    double execution_price,
    double *output_costs, std::int32_t *output_applies,
    std::int32_t *output_newly_charged) noexcept {
  constexpr std::uint64_t max_components = 1024;
  if ((component_count > 0 &&
       (rates == nullptr || methods == nullptr || enabled == nullptr ||
        applies_to == nullptr || already_charged == nullptr ||
        output_costs == nullptr || output_applies == nullptr ||
        output_newly_charged == nullptr)) ||
      component_count > max_components || (side != 0 && side != 1) ||
      !std::isfinite(position_quantity) || position_quantity < 0.0 ||
      !std::isfinite(quantity_multiplier) || quantity_multiplier <= 0.0 ||
      !std::isfinite(execution_price) || execution_price < 0.0) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  const auto quantity = position_quantity / quantity_multiplier;
  const auto value_basis = position_quantity * execution_price;
  if (!std::isfinite(quantity) || !std::isfinite(value_basis)) {
    return NKB_STATUS_OVERFLOW;
  }

  try {
    std::vector<std::int32_t> applicable_enabled(component_count);
    std::vector<std::int32_t> charge_order(component_count);
    for (std::uint64_t index = 0; index < component_count; ++index) {
      if ((enabled[index] != 0 && enabled[index] != 1) ||
          (already_charged[index] != 0 && already_charged[index] != 1) ||
          applies_to[index] < 0 || applies_to[index] > 2 ||
          methods[index] < 0 || methods[index] > 2) {
        return NKB_STATUS_INVALID_VALUE;
      }

      const bool applies = applies_to[index] == 0 ||
                           applies_to[index] == side + 1;
      output_applies[index] = applies ? 1 : 0;
      applicable_enabled[index] = enabled[index] != 0 && applies ? 1 : 0;
      charge_order[index] = already_charged[index] == 0 ? 1 : 0;
      output_newly_charged[index] =
          applicable_enabled[index] != 0 && methods[index] == 0 &&
                  already_charged[index] == 0
              ? 1
              : 0;
    }

    return trade_costs(rates, methods, applicable_enabled.data(),
                       charge_order.data(), component_count, quantity,
                       value_basis, output_costs);
  } catch (...) {
    return NKB_STATUS_INTERNAL_ERROR;
  }
}

} // namespace nikaido::backtest
