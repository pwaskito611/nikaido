#include "EntryFillAccounting.hpp"

#include "shared/numerical/fixed_point.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace nikaido::backtest {
namespace {

using RawValue = std::expected<std::int64_t, EntryFillAccountingError>;
constexpr auto scale = static_cast<__int128>(fixed_point_scale);

RawValue to_raw(double value) noexcept {
  if (!std::isfinite(value)) {
    return std::unexpected(EntryFillAccountingError::invalid_value);
  }

  const auto rounded =
      std::round(static_cast<long double>(value) * fixed_point_scale);
  if (rounded <
          static_cast<long double>(std::numeric_limits<std::int64_t>::min()) ||
      rounded >
          static_cast<long double>(std::numeric_limits<std::int64_t>::max())) {
    return std::unexpected(EntryFillAccountingError::invalid_value);
  }

  return static_cast<std::int64_t>(rounded);
}

RawValue round_divide(__int128 numerator, __int128 denominator) noexcept {
  if (denominator <= 0) {
    return std::unexpected(EntryFillAccountingError::invalid_value);
  }

  auto quotient = numerator / denominator;
  const auto remainder = numerator % denominator;
  const auto absolute_remainder = remainder < 0 ? -remainder : remainder;
  if (absolute_remainder * 2 >= denominator) {
    quotient += numerator < 0 ? -1 : 1;
  }
  if (quotient < std::numeric_limits<std::int64_t>::min() ||
      quotient > std::numeric_limits<std::int64_t>::max()) {
    return std::unexpected(EntryFillAccountingError::invalid_value);
  }

  return static_cast<std::int64_t>(quotient);
}

RawValue multiply_raw(std::int64_t left, std::int64_t right) noexcept {
  return round_divide(static_cast<__int128>(left) * right, scale);
}

double to_decimal(std::int64_t raw) noexcept {
  return static_cast<double>(raw) / static_cast<double>(fixed_point_scale);
}

} // namespace

std::expected<NkbBacktestEntryFillResult, EntryFillAccountingError>
record_entry_fill(const NkbBacktestEntryFillInput &input) {
  if (!std::isfinite(input.previous_entry_price) ||
      !std::isfinite(input.previous_position_size) ||
      !std::isfinite(input.previous_remaining_position_size) ||
      !std::isfinite(input.remaining_entry_quantity) ||
      !std::isfinite(input.fill_quantity) || !std::isfinite(input.fill_price) ||
      !std::isfinite(input.stop_loss) || !std::isfinite(input.pnl_multiplier) ||
      input.previous_position_size < 0.0 ||
      input.previous_remaining_position_size < 0.0 ||
      input.remaining_entry_quantity < 0.0 || input.fill_quantity <= 0.0 ||
      input.fill_price <= 0.0 || input.pnl_multiplier <= 0.0) {
    return std::unexpected(EntryFillAccountingError::invalid_value);
  }

  const auto previous_entry_price = to_raw(input.previous_entry_price);
  const auto previous_position_size = to_raw(input.previous_position_size);
  const auto previous_remaining_position_size =
      to_raw(input.previous_remaining_position_size);
  const auto remaining_entry_quantity = to_raw(input.remaining_entry_quantity);
  const auto fill_quantity = to_raw(input.fill_quantity);
  const auto fill_price = to_raw(input.fill_price);
  const auto stop_loss = to_raw(input.stop_loss);
  const auto pnl_multiplier = to_raw(input.pnl_multiplier);
  if (!previous_entry_price || !previous_position_size ||
      !previous_remaining_position_size || !remaining_entry_quantity ||
      !fill_quantity || !fill_price ||
      !stop_loss || !pnl_multiplier || *previous_position_size < 0 ||
      *previous_remaining_position_size < 0 ||
      *remaining_entry_quantity < 0 || *fill_quantity <= 0 ||
      *fill_price <= 0 || *pnl_multiplier <= 0) {
    return std::unexpected(EntryFillAccountingError::invalid_value);
  }

  const auto position_size = input.previous_position_size + input.fill_quantity;
  if (!std::isfinite(position_size)) {
    return std::unexpected(EntryFillAccountingError::invalid_value);
  }
  const auto position_size_raw = to_raw(position_size);
  if (!position_size_raw || *position_size_raw <= 0) {
    return std::unexpected(EntryFillAccountingError::invalid_value);
  }

  std::int64_t entry_price = *fill_price;
  if (*previous_position_size > 0) {
    const auto previous_notional =
        multiply_raw(*previous_entry_price, *previous_position_size);
    const auto fill_notional = multiply_raw(*fill_price, *fill_quantity);
    if (!previous_notional || !fill_notional) {
      return std::unexpected(EntryFillAccountingError::invalid_value);
    }
    const auto total_notional =
        static_cast<__int128>(*previous_notional) + *fill_notional;
    const auto weighted_price =
        round_divide(total_notional * scale, *position_size_raw);
    if (!weighted_price) {
      return std::unexpected(EntryFillAccountingError::invalid_value);
    }
    entry_price = *weighted_price;
  }

  const auto price_distance = static_cast<__int128>(entry_price) - *stop_loss;
  const auto absolute_price_distance =
      price_distance < 0 ? -price_distance : price_distance;
  if (absolute_price_distance > std::numeric_limits<std::int64_t>::max()) {
    return std::unexpected(EntryFillAccountingError::invalid_value);
  }
  const auto price_risk = multiply_raw(
      static_cast<std::int64_t>(absolute_price_distance), *position_size_raw);
  if (!price_risk) {
    return std::unexpected(EntryFillAccountingError::invalid_value);
  }
  const auto risk_amount = multiply_raw(*price_risk, *pnl_multiplier);
  if (!risk_amount) {
    return std::unexpected(EntryFillAccountingError::invalid_value);
  }

  const auto remaining =
      std::max(0.0, input.remaining_entry_quantity - input.fill_quantity);
  const auto remaining_position_size =
      input.previous_remaining_position_size + input.fill_quantity;
  const auto fill_ratio = input.remaining_entry_quantity > 0.0
                              ? input.fill_quantity /
                                    input.remaining_entry_quantity
                              : 0.0;
  if (!std::isfinite(remaining_position_size) || !std::isfinite(fill_ratio)) {
    return std::unexpected(EntryFillAccountingError::invalid_value);
  }
  return NkbBacktestEntryFillResult{
      .entry_price = to_decimal(entry_price),
      .position_size = position_size,
      .risk_amount = to_decimal(*risk_amount),
      .remaining_entry_quantity = remaining,
      .remaining_position_size = remaining_position_size,
      .fill_ratio = fill_ratio,
      .is_filled = remaining <= 1e-12 ? 1 : 0,
  };
}

} // namespace nikaido::backtest
