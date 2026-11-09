#ifndef NIKAIDO_STRATEGY_INDICATORS_HPP
#define NIKAIDO_STRATEGY_INDICATORS_HPP

#include "Models.hpp"

#include <expected>
#include <span>

namespace nikaido::strategy {

struct CloseAnalysis {
    std::int64_t close;
    std::int64_t fast_ema;
    std::int64_t slow_ema;
    StrategySignal pending_signal;
};

std::expected<StrategyState, StrategyError> initialize_history(
    std::span<const double> completed_closes
);

std::expected<CloseAnalysis, StrategyError> analyze_close(
    const StrategyState& state,
    double price
);

void append_close(StrategyState& state, std::int64_t close);

} // namespace nikaido::strategy

#endif
