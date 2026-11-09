#ifndef NIKAIDO_EVENTS_RUNNER_HPP
#define NIKAIDO_EVENTS_RUNNER_HPP

#include "Strategy/Models.hpp"

#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace nikaido::events_runner {

struct RunResult {
  std::vector<strategy::StrategyDecision> decisions;
  strategy::StrategyState state;
};

std::expected<RunResult, strategy::StrategyError>
run(std::span<const strategy::StrategyMarketEvent> events,
    std::span<const strategy::StrategyExecutionContext> contexts,
    std::optional<strategy::StrategyState> state = std::nullopt);

} // namespace nikaido::events_runner

#endif
