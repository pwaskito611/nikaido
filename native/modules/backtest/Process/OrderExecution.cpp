#include "OrderExecution.hpp"

#include <cmath>
#include <expected>

namespace nikaido::backtest {
namespace {

bool valid_phase(std::int32_t phase) noexcept {
  return phase >= 0 && phase <= 6;
}

bool valid_signal(std::int32_t signal) noexcept {
  return signal == 1 || signal == 2;
}

} // namespace

std::expected<NkbBacktestExitResult, OrderExecutionError>
resolve_exit(const NkbBacktestExitInput &input) {
  if (!valid_phase(input.phase) || !valid_signal(input.signal) ||
      input.requested_reason <
          static_cast<std::int32_t>(ExitRequest::automatic) ||
      input.requested_reason > static_cast<std::int32_t>(ExitRequest::market)) {
    return std::unexpected(OrderExecutionError::invalid_argument);
  }

  const auto requested_reason =
      static_cast<ExitRequest>(input.requested_reason);
  if ((requested_reason == ExitRequest::automatic &&
       (!std::isfinite(input.stop_loss) ||
        !std::isfinite(input.take_profit))) ||
      (requested_reason == ExitRequest::stop_loss &&
       !std::isfinite(input.stop_loss)) ||
      (requested_reason == ExitRequest::take_profit &&
       !std::isfinite(input.take_profit))) {
    return std::unexpected(OrderExecutionError::invalid_value);
  }

  NkbBacktestExitResult result{
      .reason = static_cast<std::int32_t>(ExitReason::none),
      .has_price = 0,
      .price = 0.0,
      .price_source = static_cast<std::int32_t>(PriceSource::none),
  };

  if (requested_reason == ExitRequest::stop_loss) {
    result.reason = static_cast<std::int32_t>(ExitReason::stop_loss);
    result.has_price = 1;
    result.price = input.stop_loss;
    result.price_source = static_cast<std::int32_t>(PriceSource::stop_loss);
    return result;
  }
  if (requested_reason == ExitRequest::take_profit) {
    result.reason = static_cast<std::int32_t>(ExitReason::take_profit);
    result.has_price = 1;
    result.price = input.take_profit;
    result.price_source = static_cast<std::int32_t>(PriceSource::take_profit);
    return result;
  }

  const bool is_long = input.signal == 1;
  const auto quote = is_long ? input.bid : input.ask;
  const auto quote_source = is_long ? PriceSource::bid : PriceSource::ask;
  if (std::isfinite(quote)) {
    result.price = quote;
    result.price_source = static_cast<std::int32_t>(quote_source);
    result.has_price = 1;
  } else if (std::isfinite(input.mid)) {
    result.price = input.mid;
    result.price_source = static_cast<std::int32_t>(PriceSource::mid);
    result.has_price = 1;
  }

  if (requested_reason == ExitRequest::market || result.has_price == 0) {
    if (requested_reason == ExitRequest::market) {
      result.reason = static_cast<std::int32_t>(ExitReason::market);
    }
    return result;
  }

  const bool stop_triggered = is_long ? result.price <= input.stop_loss
                                      : result.price >= input.stop_loss;
  if (stop_triggered) {
    result.reason = static_cast<std::int32_t>(ExitReason::stop_loss);
    result.price = input.stop_loss;
    result.price_source = static_cast<std::int32_t>(PriceSource::stop_loss);
    return result;
  }

  const bool target_triggered = is_long ? result.price >= input.take_profit
                                        : result.price <= input.take_profit;
  if (target_triggered) {
    result.reason = static_cast<std::int32_t>(ExitReason::take_profit);
    result.price = input.take_profit;
    result.price_source = static_cast<std::int32_t>(PriceSource::take_profit);
  }

  return result;
}

} // namespace nikaido::backtest
