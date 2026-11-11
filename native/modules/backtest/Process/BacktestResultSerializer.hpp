#ifndef NIKAIDO_BACKTEST_PROCESS_BACKTEST_RESULT_SERIALIZER_HPP
#define NIKAIDO_BACKTEST_PROCESS_BACKTEST_RESULT_SERIALIZER_HPP

#include "modules/backtest/Repository/BacktestDataRepository.hpp"
#include "nikaido_native.h"

#include <cstdint>
#include <span>
#include <string>

namespace nikaido::backtest::process {

std::string serialize_persisted_result(
    const repository::MarketDataSnapshot &snapshot,
    std::uint64_t timeframe_type_id, const std::string &from,
    const std::string &to, const std::string &execution_config_json,
    const NkbBacktestRuntimeConfig &config,
    const NkbBacktestRuntimeResult &result,
    std::span<const NkbBacktestRuntimeDecision> decisions,
    std::span<const NkbBacktestRuntimeOrder> orders,
    std::span<const NkbBacktestRuntimeFill> fills,
    std::span<const NkbBacktestRuntimeCashFlow> cash_flows);

} // namespace nikaido::backtest::process

#endif