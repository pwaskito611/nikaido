#include "CashFlowAmount.hpp"

#include "shared/numerical/fixed_point.hpp"

#include <charconv>
#include <cmath>
#include <limits>
#include <string_view>
#include <system_error>

namespace nikaido::backtest {
namespace {

template <typename Fixed>
std::expected<Fixed, CashFlowAmountError> to_fixed(double value) noexcept {
  if (!std::isfinite(value)) {
    return std::unexpected(CashFlowAmountError::invalid_input);
  }

  char buffer[64]{};
  const auto [end, error] =
      std::to_chars(buffer, buffer + sizeof(buffer), value,
                    std::chars_format::fixed, Fixed::fractional_digits);
  if (error != std::errc{}) {
    return std::unexpected(CashFlowAmountError::invalid_input);
  }

  const auto fixed = Fixed::from_decimal(
      std::string_view(buffer, static_cast<std::size_t>(end - buffer)));
  if (!fixed) {
    return std::unexpected(CashFlowAmountError::overflow);
  }
  return *fixed;
}

} // namespace

std::expected<double, CashFlowAmountError>
cash_flow_amount(const NkbBacktestCashFlowInput &input) noexcept {
  if (!std::isfinite(input.amount_per_unit) || input.amount_per_unit <= 0.0 ||
      !std::isfinite(input.quantity) || input.quantity <= 0.0 ||
      (input.is_long != 0 && input.is_long != 1)) {
    return std::unexpected(CashFlowAmountError::invalid_input);
  }

  const auto amount_per_unit = to_fixed<Price>(input.amount_per_unit);
  const auto quantity = to_fixed<Quantity>(input.quantity);
  if (!amount_per_unit || !quantity) {
    return std::unexpected(CashFlowAmountError::overflow);
  }

  const auto amount = multiply(*amount_per_unit, *quantity);
  if (!amount) {
    return std::unexpected(CashFlowAmountError::overflow);
  }
  const auto signed_amount = input.is_long != 0
                                 ? amount->raw()
                                 : -static_cast<__int128>(amount->raw());
  if (signed_amount < std::numeric_limits<std::int64_t>::min() ||
      signed_amount > std::numeric_limits<std::int64_t>::max()) {
    return std::unexpected(CashFlowAmountError::overflow);
  }

  return static_cast<double>(static_cast<std::int64_t>(signed_amount)) /
         static_cast<double>(fixed_point_scale);
}

} // namespace nikaido::backtest
