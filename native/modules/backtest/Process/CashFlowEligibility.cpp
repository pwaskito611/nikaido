#include "CashFlowEligibility.hpp"

#include "CashFlowAmount.hpp"

#include <cmath>

namespace nikaido::backtest {

std::int32_t
evaluate_cash_flow(const NkbBacktestCashFlowEligibilityInput &input,
                   NkbBacktestCashFlowEligibilityResult &output) noexcept {
  const auto valid_boolean = [](std::int32_t value) {
    return value == 0 || value == 1;
  };
  if (!valid_boolean(input.include_cash_flows) ||
      !valid_boolean(input.has_ex_date) ||
      !valid_boolean(input.already_processed) ||
      !valid_boolean(input.has_open_position) ||
      !valid_boolean(input.is_long) || !std::isfinite(input.quantity) ||
      input.quantity < 0.0) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  const bool eligible =
      input.include_cash_flows != 0 && input.event_type == 1 &&
      input.has_ex_date != 0 &&
      input.ex_date_timestamp_micros <= input.candle_timestamp_micros &&
      input.available_timestamp_micros <= input.ex_date_timestamp_micros &&
      (input.status == 1 || input.status == 2) && input.already_processed == 0;
  output.is_eligible = eligible ? 1 : 0;
  output.amount = 0.0;
  if (!eligible || input.has_open_position == 0 || input.quantity <= 1e-12) {
    return NKB_STATUS_OK;
  }

  const auto amount = cash_flow_amount(NkbBacktestCashFlowInput{
      .amount_per_unit = input.amount_per_unit,
      .quantity = input.quantity,
      .is_long = input.is_long,
  });
  if (!amount) {
    return amount.error() == CashFlowAmountError::invalid_input
               ? NKB_STATUS_INVALID_VALUE
               : NKB_STATUS_OVERFLOW;
  }
  output.amount = *amount;
  return NKB_STATUS_OK;
}

} // namespace nikaido::backtest
