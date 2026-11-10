#include "CapitalAccounting.hpp"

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
  if (!std::isfinite(value)) {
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

std::int32_t apply_capital_adjustments(double current_capital,
                                       const double *adjustments,
                                       std::uint64_t adjustment_count,
                                       double &output_capital) noexcept {
  constexpr std::uint64_t max_adjustments = 1024;
  if ((adjustment_count > 0 && adjustments == nullptr) ||
      adjustment_count > max_adjustments) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  std::int64_t capital_raw = 0;
  auto status = to_raw(current_capital, capital_raw);
  if (status != NKB_STATUS_OK) {
    return status;
  }

  __int128 adjusted_capital = capital_raw;
  for (std::uint64_t index = 0; index < adjustment_count; ++index) {
    std::int64_t adjustment_raw = 0;
    status = to_raw(adjustments[index], adjustment_raw);
    if (status != NKB_STATUS_OK) {
      return status;
    }
    adjusted_capital += adjustment_raw;
    if (adjusted_capital < std::numeric_limits<std::int64_t>::min() ||
        adjusted_capital > std::numeric_limits<std::int64_t>::max()) {
      return NKB_STATUS_OVERFLOW;
    }
  }

  output_capital =
      static_cast<double>(static_cast<std::int64_t>(adjusted_capital)) /
      static_cast<double>(fixed_point_scale);
  return NKB_STATUS_OK;
}

} // namespace nikaido::backtest
