#include "EntryPreparation.hpp"

#include "shared/numerical/fixed_point.hpp"

#include <cmath>
#include <expected>
#include <limits>

namespace nikaido::backtest {
namespace {

using RawValue = std::expected<std::int64_t, EntryPreparationError>;
constexpr auto scale = static_cast<__int128>(fixed_point_scale);

bool finite_positive(double value) noexcept {
  return std::isfinite(value) && value > 0.0;
}

RawValue to_raw(double value) noexcept {
  if (!std::isfinite(value)) {
    return std::unexpected(EntryPreparationError::invalid_value);
  }

  const auto rounded =
      std::round(static_cast<long double>(value) * fixed_point_scale);
  if (rounded <
          static_cast<long double>(std::numeric_limits<std::int64_t>::min()) ||
      rounded >
          static_cast<long double>(std::numeric_limits<std::int64_t>::max())) {
    return std::unexpected(EntryPreparationError::invalid_value);
  }

  return static_cast<std::int64_t>(rounded);
}

RawValue round_divide(__int128 numerator, __int128 denominator) noexcept {
  if (denominator <= 0) {
    return std::unexpected(EntryPreparationError::invalid_value);
  }

  auto quotient = numerator / denominator;
  const auto remainder = numerator % denominator;
  const auto absolute_remainder = remainder < 0 ? -remainder : remainder;
  if (absolute_remainder * 2 >= denominator) {
    quotient += numerator < 0 ? -1 : 1;
  }
  if (quotient < std::numeric_limits<std::int64_t>::min() ||
      quotient > std::numeric_limits<std::int64_t>::max()) {
    return std::unexpected(EntryPreparationError::invalid_value);
  }

  return static_cast<std::int64_t>(quotient);
}

double to_decimal(std::int64_t raw) noexcept {
  return static_cast<double>(raw) / static_cast<double>(fixed_point_scale);
}

RawValue multiply_raw(std::int64_t left, std::int64_t right) noexcept {
  return round_divide(static_cast<__int128>(left) * right, scale);
}

RawValue divide_raw(std::int64_t numerator, std::int64_t denominator) noexcept {
  if (denominator <= 0) {
    return std::unexpected(EntryPreparationError::invalid_value);
  }

  return round_divide(static_cast<__int128>(numerator) * scale, denominator);
}

} // namespace

std::expected<NkbBacktestEntryResult, EntryPreparationError>
prepare_entry(const NkbBacktestEntryInput &input) {
  if (!finite_positive(input.strategy_quantity) ||
      !finite_positive(input.quantity_step) ||
      !finite_positive(input.minimum_quantity) ||
      !finite_positive(input.position_multiplier) ||
      !finite_positive(input.pnl_per_price_unit) ||
      !finite_positive(input.requested_entry_price) ||
      !std::isfinite(input.stop_loss)) {
    return std::unexpected(EntryPreparationError::invalid_value);
  }

  const auto strategy_quantity = to_raw(input.strategy_quantity);
  const auto quantity_step = to_raw(input.quantity_step);
  const auto minimum_quantity = to_raw(input.minimum_quantity);
  const auto position_multiplier = to_raw(input.position_multiplier);
  const auto pnl_per_price_unit = to_raw(input.pnl_per_price_unit);
  const auto requested_entry_price = to_raw(input.requested_entry_price);
  const auto stop_loss = to_raw(input.stop_loss);
  if (!strategy_quantity || !quantity_step || !minimum_quantity ||
      !position_multiplier || !pnl_per_price_unit || !requested_entry_price ||
      !stop_loss || *quantity_step <= 0 || *minimum_quantity <= 0 ||
      *position_multiplier <= 0 || *pnl_per_price_unit <= 0 ||
      *requested_entry_price <= 0) {
    return std::unexpected(EntryPreparationError::invalid_value);
  }

  const auto normalized_quantity =
      (*strategy_quantity / *quantity_step) * *quantity_step;
  const auto pnl_multiplier =
      divide_raw(*pnl_per_price_unit, *position_multiplier);
  if (!pnl_multiplier) {
    return std::unexpected(pnl_multiplier.error());
  }

  NkbBacktestEntryResult result{
      .rejection_reason = static_cast<std::int32_t>(EntryRejection::none),
      .strategy_quantity = to_decimal(normalized_quantity),
      .requested_position_size = 0.0,
      .pnl_multiplier = to_decimal(*pnl_multiplier),
      .requested_risk_amount = 0.0,
  };

  if (normalized_quantity < *minimum_quantity) {
    result.rejection_reason =
        static_cast<std::int32_t>(EntryRejection::below_minimum_quantity);
    return result;
  }

  const auto requested_position_size =
      multiply_raw(normalized_quantity, *position_multiplier);
  const auto price_distance =
      static_cast<__int128>(*requested_entry_price) - *stop_loss;
  const auto absolute_price_distance =
      price_distance < 0 ? -price_distance : price_distance;
  if (!requested_position_size ||
      absolute_price_distance > std::numeric_limits<std::int64_t>::max()) {
    return std::unexpected(EntryPreparationError::invalid_value);
  }
  const auto price_risk =
      multiply_raw(static_cast<std::int64_t>(absolute_price_distance),
                   *requested_position_size);
  if (!price_risk) {
    return std::unexpected(price_risk.error());
  }
  const auto requested_risk_amount = multiply_raw(*price_risk, *pnl_multiplier);
  if (!requested_risk_amount) {
    return std::unexpected(EntryPreparationError::invalid_value);
  }

  result.requested_position_size = to_decimal(*requested_position_size);
  result.requested_risk_amount = to_decimal(*requested_risk_amount);
  return result;
}

std::expected<NkbBacktestMarginResult, MarginCheckError>
check_initial_margin(const NkbBacktestMarginInput &input) {
  if (!finite_positive(input.position_size) ||
      !finite_positive(input.entry_price) ||
      !std::isfinite(input.initial_margin_rate) ||
      input.initial_margin_rate <= 0.0 || input.initial_margin_rate > 100.0 ||
      !std::isfinite(input.available_capital)) {
    return std::unexpected(MarginCheckError::invalid_value);
  }

  const auto position_size = to_raw(input.position_size);
  const auto entry_price = to_raw(input.entry_price);
  const auto initial_margin_rate = to_raw(input.initial_margin_rate);
  const auto available_capital = to_raw(input.available_capital);
  if (!position_size || !entry_price || !initial_margin_rate ||
      !available_capital || *position_size <= 0 || *entry_price <= 0 ||
      *initial_margin_rate <= 0) {
    return std::unexpected(MarginCheckError::invalid_value);
  }

  const auto notional = multiply_raw(*position_size, *entry_price);
  if (!notional) {
    return std::unexpected(MarginCheckError::invalid_value);
  }
  const auto required_margin = round_divide(
      static_cast<__int128>(*notional) * *initial_margin_rate, scale * 100);
  if (!required_margin) {
    return std::unexpected(MarginCheckError::invalid_value);
  }

  return NkbBacktestMarginResult{
      .has_sufficient_capital = *required_margin <= *available_capital ? 1 : 0,
      .required_initial_margin = to_decimal(*required_margin),
  };
}

} // namespace nikaido::backtest
