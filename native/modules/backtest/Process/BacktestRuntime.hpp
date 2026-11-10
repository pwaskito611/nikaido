#ifndef NIKAIDO_BACKTEST_RUNTIME_HPP
#define NIKAIDO_BACKTEST_RUNTIME_HPP

#include "nikaido_native.h"

#include <cstdint>

namespace nikaido::backtest {

std::int32_t run_backtest(
    const NkbBacktestInputCandle *candles, uint64_t candle_count,
    const NkbBacktestRuntimeConfig *config,
    const NkbBacktestCashFlow *cash_flows, uint64_t cash_flow_count,
    NkbStrategyState *strategy_state, NkbBacktestRuntimeDecision *decisions,
    uint64_t decision_capacity, NkbBacktestRuntimeOrder *orders,
    uint64_t order_capacity, NkbBacktestRuntimeFill *fills,
    uint64_t fill_capacity, NkbBacktestRuntimeCashFlow *cash_flow_events,
    uint64_t cash_flow_event_capacity, NkbBacktestRuntimeResult *output);

} // namespace nikaido::backtest

#endif
