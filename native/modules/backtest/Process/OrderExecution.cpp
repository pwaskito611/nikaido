#include "OrderExecution.hpp"

#include <algorithm>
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

std::expected<NkbBacktestExitResult, OrderExecutionError>
resolve_order_exit(const NkbBacktestExitInput &input,
                   std::int32_t has_open_position,
                   std::int32_t strategy_close_requested) {
  if (!valid_phase(input.phase) || !valid_signal(input.signal) ||
      (has_open_position != 0 && has_open_position != 1) ||
      (strategy_close_requested != 0 && strategy_close_requested != 1) ||
      input.requested_reason <
          static_cast<std::int32_t>(ExitRequest::automatic) ||
      input.requested_reason > static_cast<std::int32_t>(ExitRequest::market)) {
    return std::unexpected(OrderExecutionError::invalid_argument);
  }

  if (input.requested_reason !=
      static_cast<std::int32_t>(ExitRequest::automatic)) {
    return resolve_exit(input);
  }

  if (has_open_position != 0) {
    const auto automatic_exit = resolve_exit(input);
    if (!automatic_exit ||
        automatic_exit->reason != static_cast<std::int32_t>(ExitReason::none)) {
      return automatic_exit;
    }
  }

  if (strategy_close_requested != 0) {
    auto market_exit = input;
    market_exit.requested_reason =
        static_cast<std::int32_t>(ExitRequest::market);
    return resolve_exit(market_exit);
  }

  return NkbBacktestExitResult{
      .reason = static_cast<std::int32_t>(ExitReason::none),
      .has_price = 0,
      .price = 0.0,
      .price_source = static_cast<std::int32_t>(PriceSource::none),
  };
}

std::expected<NkbBacktestLimitEntryResult, OrderExecutionError>
resolve_limit_entry(const NkbBacktestLimitEntryInput &input) {
  if ((input.has_point_price != 0 && input.has_point_price != 1) ||
      (input.is_buy != 0 && input.is_buy != 1) ||
      (input.is_open != 0 && input.is_open != 1)) {
    return std::unexpected(OrderExecutionError::invalid_argument);
  }
  if (!std::isfinite(input.limit_price) || input.limit_price <= 0.0 ||
      (input.has_point_price != 0 &&
       (!std::isfinite(input.point_price) || input.point_price <= 0.0))) {
    return std::unexpected(OrderExecutionError::invalid_value);
  }

  if (input.has_point_price == 0 ||
      (input.is_buy != 0 ? input.point_price > input.limit_price
                         : input.point_price < input.limit_price)) {
    return NkbBacktestLimitEntryResult{.has_fill = 0,
                                       .reference_price = 0.0};
  }

  return NkbBacktestLimitEntryResult{
      .has_fill = 1,
      .reference_price = input.is_open != 0 ? input.point_price
                                            : input.limit_price,
  };
}

std::expected<NkbBacktestLimitExecutionResult, OrderExecutionError>
limit_execution_price(const NkbBacktestLimitExecutionInput &input) {
  if (input.is_buy != 0 && input.is_buy != 1) {
    return std::unexpected(OrderExecutionError::invalid_argument);
  }
  if (!std::isfinite(input.execution_price) || input.execution_price <= 0.0 ||
      !std::isfinite(input.limit_price) || input.limit_price <= 0.0) {
    return std::unexpected(OrderExecutionError::invalid_value);
  }

  return NkbBacktestLimitExecutionResult{
      .price = input.is_buy != 0
                   ? std::min(input.limit_price, input.execution_price)
                   : std::max(input.limit_price, input.execution_price),
  };
}

std::expected<NkbBacktestObservedPriceResult, OrderExecutionError>
observe_intrabar_price(std::int32_t phase, std::int32_t is_ask,
                       std::span<const double> generic_prices,
                       std::span<const double> bid_prices,
                       std::span<const double> ask_prices) {
  if (phase < 0 || phase > 6 || (is_ask != 0 && is_ask != 1) ||
      generic_prices.size() != 7 || bid_prices.size() != 7 ||
      ask_prices.size() != 7) {
    return std::unexpected(OrderExecutionError::invalid_argument);
  }

  const auto index = static_cast<std::size_t>(phase);
  const auto quote = is_ask != 0 ? ask_prices[index] : bid_prices[index];
  if (std::isfinite(quote)) {
    return NkbBacktestObservedPriceResult{
        .has_price = 1,
        .price = quote,
        .source = (is_ask != 0 ? 14 : 7) + phase,
    };
  }

  const auto generic = generic_prices[index];
  return NkbBacktestObservedPriceResult{
      .has_price = std::isfinite(generic) ? 1 : 0,
      .price = std::isfinite(generic) ? generic : 0.0,
      .source = phase,
  };
}

} // namespace nikaido::backtest
