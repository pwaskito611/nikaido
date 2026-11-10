#include "ExitFillAccounting.hpp"

#include "RealizedProfitLoss.hpp"
#include "shared/numerical/fixed_point.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <string_view>
#include <system_error>

namespace nikaido::backtest {
namespace {

using RawValue = std::expected<std::int64_t, ExitFillAccountingError>;

RawValue to_raw(double value) {
  if (!std::isfinite(value)) {
    return std::unexpected(ExitFillAccountingError::invalid_value);
  }

  char buffer[64]{};
  const auto [end, error] =
      std::to_chars(buffer, buffer + sizeof(buffer), value,
                    std::chars_format::fixed, Money::fractional_digits);
  if (error != std::errc{}) {
    return std::unexpected(ExitFillAccountingError::invalid_value);
  }
  const auto fixed = Money::from_decimal(
      std::string_view(buffer, static_cast<std::size_t>(end - buffer)));
  if (!fixed) {
    return std::unexpected(ExitFillAccountingError::overflow);
  }

  return fixed->raw();
}

bool fits_money(__int128 value) noexcept {
  return value >= std::numeric_limits<std::int64_t>::min() &&
         value <= std::numeric_limits<std::int64_t>::max();
}

double to_decimal(std::int64_t raw) noexcept {
  return static_cast<double>(raw) / static_cast<double>(fixed_point_scale);
}

} // namespace

std::expected<NkbBacktestExitFillResult, ExitFillAccountingError>
record_exit_fill(const NkbBacktestExitFillInput &input,
                 const double *trade_costs, std::uint64_t trade_cost_count) {
  if ((trade_cost_count > 0 && trade_costs == nullptr) ||
      trade_cost_count > 1024 || !std::isfinite(input.quantity) ||
      input.quantity <= 0.0 || !std::isfinite(input.remaining_position_size) ||
      input.remaining_position_size < 0.0 ||
      !std::isfinite(input.closed_position_size) ||
      input.closed_position_size < 0.0 ||
      (input.has_close_price != 0 && input.has_close_price != 1) ||
      (input.has_close_price != 0 &&
       (!std::isfinite(input.close_price) || input.close_price <= 0.0)) ||
      !std::isfinite(input.realized_profit_loss) ||
      !std::isfinite(input.gross_realized_profit_loss)) {
    return std::unexpected(ExitFillAccountingError::invalid_value);
  }

  __int128 total_costs_raw = 0;
  for (std::uint64_t index = 0; index < trade_cost_count; ++index) {
    if (!std::isfinite(trade_costs[index]) || trade_costs[index] < 0.0) {
      return std::unexpected(ExitFillAccountingError::invalid_value);
    }
    const auto cost = to_raw(trade_costs[index]);
    if (!cost) {
      return std::unexpected(cost.error());
    }
    total_costs_raw += *cost;
    if (!fits_money(total_costs_raw)) {
      return std::unexpected(ExitFillAccountingError::overflow);
    }
  }

  const auto quantity = std::min(input.quantity, input.remaining_position_size);
  if (quantity <= 0.0) {
    return std::unexpected(ExitFillAccountingError::invalid_value);
  }
  const auto gross = realized_profit_loss(NkbBacktestProfitLossInput{
      .entry_price = input.entry_price,
      .exit_price = input.exit_price,
      .quantity = quantity,
      .pnl_multiplier = input.pnl_multiplier,
      .is_long = input.is_long,
  });
  if (!gross) {
    return std::unexpected(gross.error() == RealizedProfitLossError::overflow
                               ? ExitFillAccountingError::overflow
                               : ExitFillAccountingError::invalid_value);
  }

  const auto gross_raw = to_raw(*gross);
  const auto realized_raw = to_raw(input.realized_profit_loss);
  const auto gross_realized_raw = to_raw(input.gross_realized_profit_loss);
  if (!gross_raw || !realized_raw || !gross_realized_raw) {
    return std::unexpected(ExitFillAccountingError::overflow);
  }
  const auto net_raw = static_cast<__int128>(*gross_raw) - total_costs_raw;
  const auto realized_raw_next = static_cast<__int128>(*realized_raw) + net_raw;
  const auto gross_realized_raw_next =
      static_cast<__int128>(*gross_realized_raw) + *gross_raw;
  if (!fits_money(net_raw) || !fits_money(realized_raw_next) ||
      !fits_money(gross_realized_raw_next)) {
    return std::unexpected(ExitFillAccountingError::overflow);
  }
  const auto net = to_decimal(static_cast<std::int64_t>(net_raw));
  const auto realized =
      to_decimal(static_cast<std::int64_t>(realized_raw_next));
  const auto gross_realized =
      to_decimal(static_cast<std::int64_t>(gross_realized_raw_next));
  const auto closed = input.closed_position_size + quantity;
  const auto remaining =
      std::max(0.0, input.remaining_position_size - quantity);
    const auto fill_ratio = input.remaining_position_size > 0.0
                  ? quantity / input.remaining_position_size
                  : 0.0;
  if (!std::isfinite(net) || !std::isfinite(realized) ||
      !std::isfinite(gross_realized) || !std::isfinite(closed) ||
      !std::isfinite(remaining) || !std::isfinite(fill_ratio)) {
    return std::unexpected(ExitFillAccountingError::overflow);
  }

  double close_price = input.exit_price;
  if (input.has_close_price != 0) {
    const auto previous_closed = input.closed_position_size;
    if (previous_closed <= 0.0 || !std::isfinite(input.exit_price) ||
        input.exit_price <= 0.0) {
      return std::unexpected(ExitFillAccountingError::invalid_value);
    }
    close_price =
        (input.close_price * previous_closed + input.exit_price * quantity) /
        closed;
  }
  if (!std::isfinite(close_price) || close_price <= 0.0) {
    return std::unexpected(ExitFillAccountingError::overflow);
  }

  return NkbBacktestExitFillResult{
      .gross_profit_loss = to_decimal(*gross_raw),
      .net_profit_loss = net,
      .realized_profit_loss = realized,
      .gross_realized_profit_loss = gross_realized,
      .total_costs = to_decimal(static_cast<std::int64_t>(total_costs_raw)),
      .remaining_position_size = remaining,
      .closed_position_size = closed,
      .close_price = close_price,
      .filled_quantity = quantity,
      .fill_ratio = fill_ratio,
      .is_filled = remaining <= 1e-12 ? 1 : 0,
  };
}

} // namespace nikaido::backtest
