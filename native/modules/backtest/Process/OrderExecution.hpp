#ifndef NIKAIDO_BACKTEST_ORDER_EXECUTION_HPP
#define NIKAIDO_BACKTEST_ORDER_EXECUTION_HPP

#include "modules/backtest/Domain/BacktestTypes.hpp"
#include "nikaido_native.h"

#include <expected>
#include <span>

namespace nikaido::backtest {

std::expected<NkbBacktestExitResult, OrderExecutionError>
resolve_exit(const NkbBacktestExitInput &input);
std::expected<NkbBacktestExitResult, OrderExecutionError>
resolve_order_exit(const NkbBacktestExitInput &input,
				   std::int32_t has_open_position,
				   std::int32_t strategy_close_requested);

std::expected<NkbBacktestLimitEntryResult, OrderExecutionError>
resolve_limit_entry(const NkbBacktestLimitEntryInput &input);

std::expected<NkbBacktestLimitExecutionResult, OrderExecutionError>
limit_execution_price(const NkbBacktestLimitExecutionInput &input);

std::expected<NkbBacktestObservedPriceResult, OrderExecutionError>
observe_intrabar_price(std::int32_t phase, std::int32_t is_ask,
					   std::span<const double> generic_prices,
					   std::span<const double> bid_prices,
					   std::span<const double> ask_prices);

} // namespace nikaido::backtest

#endif
