#include "EntryNotionalDays.hpp"

#include "shared/numerical/fixed_point.hpp"

#include <charconv>
#include <cmath>
#include <limits>
#include <string_view>
#include <system_error>

namespace nikaido::backtest {
namespace {

constexpr std::uint64_t maximum_entry_lots = 1'000'000;
constexpr auto scale = static_cast<__int128>(fixed_point_scale);

template <typename Fixed>
std::expected<std::int64_t, EntryNotionalDaysError>
to_raw(double value) noexcept {
  if (!std::isfinite(value)) {
    return std::unexpected(EntryNotionalDaysError::invalid_input);
  }

  char buffer[64]{};
  const auto [end, error] =
      std::to_chars(buffer, buffer + sizeof(buffer), value,
                    std::chars_format::fixed, Fixed::fractional_digits);
  if (error != std::errc{}) {
    return std::unexpected(EntryNotionalDaysError::overflow);
  }

  const auto fixed = Fixed::from_decimal(
      std::string_view(buffer, static_cast<std::size_t>(end - buffer)));
  if (!fixed) {
    return std::unexpected(EntryNotionalDaysError::overflow);
  }
  return fixed->raw();
}

std::expected<std::int64_t, EntryNotionalDaysError>
round_divide(__int128 numerator, __int128 denominator) noexcept {
  auto quotient = numerator / denominator;
  const auto remainder = numerator % denominator;
  const auto absolute_remainder = remainder < 0 ? -remainder : remainder;
  if (absolute_remainder * 2 >= denominator) {
    quotient += numerator < 0 ? -1 : 1;
  }
  if (quotient < std::numeric_limits<std::int64_t>::min() ||
      quotient > std::numeric_limits<std::int64_t>::max()) {
    return std::unexpected(EntryNotionalDaysError::overflow);
  }
  return static_cast<std::int64_t>(quotient);
}

} // namespace

std::expected<EntryNotionalDaysResult, EntryNotionalDaysError>
consume_entry_notional_days(std::span<const NkbBacktestEntryLot> entry_lots,
                            double exit_quantity, std::int64_t exit_timestamp) {
  if (entry_lots.size() > maximum_entry_lots || !std::isfinite(exit_quantity) ||
      exit_quantity < 0.0) {
    return std::unexpected(EntryNotionalDaysError::invalid_input);
  }

  const auto requested_quantity = to_raw<Quantity>(exit_quantity);
  if (!requested_quantity || *requested_quantity < 0) {
    return std::unexpected(EntryNotionalDaysError::invalid_input);
  }

  EntryNotionalDaysResult result{
      .notional_days = 0.0,
      .consumed_quantities = std::vector<double>(entry_lots.size(), 0.0),
      .remaining_entry_lots = std::vector<NkbBacktestEntryLot>(
          entry_lots.begin(), entry_lots.end()),
  };
  if (*requested_quantity == 0) {
    return result;
  }

  auto remaining = *requested_quantity;
  __int128 notional_seconds_raw = 0;
  for (std::size_t index = 0; index < entry_lots.size() && remaining > 0;
       ++index) {
    const auto &lot = entry_lots[index];
    if (!std::isfinite(lot.quantity) || lot.quantity <= 0.0 ||
        !std::isfinite(lot.price) || lot.price <= 0.0) {
      return std::unexpected(EntryNotionalDaysError::invalid_input);
    }
    if (lot.timestamp > exit_timestamp) {
      return std::unexpected(EntryNotionalDaysError::exit_precedes_entry);
    }

    const auto lot_quantity = to_raw<Quantity>(lot.quantity);
    const auto entry_price = to_raw<Price>(lot.price);
    if (!lot_quantity || !entry_price || *lot_quantity <= 0 ||
        *entry_price <= 0) {
      return std::unexpected(EntryNotionalDaysError::invalid_input);
    }

    const auto consumed = std::min(remaining, *lot_quantity);
    const auto notional =
        round_divide(static_cast<__int128>(consumed) * *entry_price, scale);
    if (!notional) {
      return std::unexpected(notional.error());
    }

    const auto duration_seconds =
        static_cast<__int128>(exit_timestamp) - lot.timestamp;
    const auto max_notional_seconds =
        static_cast<__int128>(std::numeric_limits<std::int64_t>::max()) *
            86'400 +
        86'400;
    if (*notional > 0 &&
        duration_seconds >
            (max_notional_seconds - notional_seconds_raw) / *notional) {
      return std::unexpected(EntryNotionalDaysError::overflow);
    }
    notional_seconds_raw += static_cast<__int128>(*notional) * duration_seconds;
    result.consumed_quantities[index] =
        static_cast<double>(consumed) / static_cast<double>(fixed_point_scale);
    result.remaining_entry_lots[index].quantity =
        lot.quantity - result.consumed_quantities[index];
    if (result.remaining_entry_lots[index].quantity < 0.0) {
      result.remaining_entry_lots[index].quantity = 0.0;
    }
    remaining -= consumed;
  }

  if (remaining > 0) {
    return std::unexpected(EntryNotionalDaysError::insufficient_entry_quantity);
  }

  const auto notional_days_raw = round_divide(notional_seconds_raw, 86'400);
  if (!notional_days_raw) {
    return std::unexpected(notional_days_raw.error());
  }
  result.notional_days = static_cast<double>(*notional_days_raw) /
                         static_cast<double>(fixed_point_scale);
  return result;
}

} // namespace nikaido::backtest
