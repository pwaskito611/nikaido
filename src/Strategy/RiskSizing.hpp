#ifndef NIKAIDO_STRATEGY_RISK_SIZING_HPP
#define NIKAIDO_STRATEGY_RISK_SIZING_HPP

#include "Models.hpp"

#include <expected>

namespace nikaido::strategy {

std::expected<StrategyDecision, StrategyError> calculate_entry(
    const StrategyMarketEvent& event,
    const StrategyExecutionContext& context,
    StrategySignal signal
);

} // namespace nikaido::strategy

#endif
