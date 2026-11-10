#include "TradeCostTotals.hpp"

#include "nikaido_native.h"
#include "shared/numerical/fixed_point.hpp"

#include <charconv>
#include <cmath>
#include <limits>
#include <string_view>
#include <system_error>

namespace nikaido::backtest {
namespace {

std::int32_t to_raw(double value, std::int64_t &output) noexcept {
  if (!std::isfinite(value) || value < 0.0) {
    return NKB_STATUS_INVALID_VALUE;
  }

  char buffer[64]{};
  const auto [end, error] =
      std::to_chars(buffer, buffer + sizeof(buffer), value,
                    std::chars_format::fixed, Money::fractional_digits);
  if (error != std::errc{}) {
    return NKB_STATUS_INVALID_VALUE;
  }

  const auto fixed = Money::from_decimal(
      std::string_view(buffer, static_cast<std::size_t>(end - buffer)));
  if (!fixed) {
    return NKB_STATUS_OVERFLOW;
  }
  output = fixed->raw();
  return NKB_STATUS_OK;
}

} // namespace

std::int32_t accumulate_trade_cost_totals(const double *current_totals,
                                          const double *costs,
                                          std::uint64_t cost_count,
                                          double *output_totals) noexcept {
  constexpr std::uint64_t max_costs = 1024;
  if (cost_count == 0 || current_totals == nullptr || costs == nullptr ||
      output_totals == nullptr || cost_count > max_costs) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  for (std::uint64_t index = 0; index < cost_count; ++index) {
    std::int64_t current_raw = 0;
    std::int64_t cost_raw = 0;
    auto status = to_raw(current_totals[index], current_raw);
    if (status != NKB_STATUS_OK) {
      return status;
    }
    status = to_raw(costs[index], cost_raw);
    if (status != NKB_STATUS_OK) {
      return status;
    }

    const auto total_raw = static_cast<__int128>(current_raw) + cost_raw;
    if (total_raw > std::numeric_limits<std::int64_t>::max()) {
      return NKB_STATUS_OVERFLOW;
    }
    output_totals[index] =
        static_cast<double>(static_cast<std::int64_t>(total_raw)) /
        static_cast<double>(fixed_point_scale);
  }

  return NKB_STATUS_OK;
}

} // namespace nikaido::backtest
