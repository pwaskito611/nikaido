#include "RealizedProfitLoss.hpp"

#include "shared/numerical/fixed_point.hpp"

#include <charconv>
#include <cmath>
#include <limits>
#include <string_view>
#include <system_error>

namespace nikaido::backtest {
namespace {

using RawValue = std::expected<std::int64_t, RealizedProfitLossError>;
constexpr auto scale = static_cast<__int128>(fixed_point_scale);

template <typename Fixed> RawValue to_raw(double value) noexcept {
  if (!std::isfinite(value)) {
    return std::unexpected(RealizedProfitLossError::invalid_input);
  }

  char buffer[64]{};
  const auto [end, error] =
      std::to_chars(buffer, buffer + sizeof(buffer), value,
                    std::chars_format::fixed, Fixed::fractional_digits);
  if (error != std::errc{}) {
    return std::unexpected(RealizedProfitLossError::invalid_input);
  }
  const auto fixed = Fixed::from_decimal(
      std::string_view(buffer, static_cast<std::size_t>(end - buffer)));
  if (!fixed) {
    return std::unexpected(RealizedProfitLossError::overflow);
  }
  return fixed->raw();
}

RawValue round_divide(__int128 numerator, __int128 denominator) noexcept {
  auto quotient = numerator / denominator;
  const auto remainder = numerator % denominator;
  const auto absolute_remainder = remainder < 0 ? -remainder : remainder;
  if (absolute_remainder * 2 >= denominator) {
    quotient += numerator < 0 ? -1 : 1;
  }
  if (quotient < std::numeric_limits<std::int64_t>::min() ||
      quotient > std::numeric_limits<std::int64_t>::max()) {
    return std::unexpected(RealizedProfitLossError::overflow);
  }
  return static_cast<std::int64_t>(quotient);
}

} // namespace

std::expected<double, RealizedProfitLossError>
realized_profit_loss(const NkbBacktestProfitLossInput &input) noexcept {
  if (!std::isfinite(input.entry_price) || input.entry_price <= 0.0 ||
      !std::isfinite(input.exit_price) || input.exit_price <= 0.0 ||
      !std::isfinite(input.quantity) || input.quantity <= 0.0 ||
      !std::isfinite(input.pnl_multiplier) || input.pnl_multiplier <= 0.0 ||
      (input.is_long != 0 && input.is_long != 1)) {
    return std::unexpected(RealizedProfitLossError::invalid_input);
  }

  const auto entry_price = to_raw<Price>(input.entry_price);
  const auto exit_price = to_raw<Price>(input.exit_price);
  const auto quantity = to_raw<Quantity>(input.quantity);
  const auto pnl_multiplier = to_raw<Quantity>(input.pnl_multiplier);
  if (!entry_price || !exit_price || !quantity || !pnl_multiplier) {
    return std::unexpected(RealizedProfitLossError::overflow);
  }
  if (*entry_price <= 0 || *exit_price <= 0 || *quantity <= 0 ||
      *pnl_multiplier <= 0) {
    return std::unexpected(RealizedProfitLossError::invalid_input);
  }

  const auto price_move =
      input.is_long != 0 ? static_cast<__int128>(*exit_price) - *entry_price
                         : static_cast<__int128>(*entry_price) - *exit_price;
  const auto price_quantity = round_divide(price_move * *quantity, scale);
  if (!price_quantity) {
    return std::unexpected(price_quantity.error());
  }
  const auto profit_loss = round_divide(
      static_cast<__int128>(*price_quantity) * *pnl_multiplier, scale);
  if (!profit_loss) {
    return std::unexpected(profit_loss.error());
  }

  return static_cast<double>(*profit_loss) /
         static_cast<double>(fixed_point_scale);
}

} // namespace nikaido::backtest
