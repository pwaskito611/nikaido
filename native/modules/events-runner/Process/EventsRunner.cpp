#include "EventsRunner.hpp"

#include "main.hpp"

#include <utility>

namespace nikaido::events_runner {

std::expected<RunResult, strategy::StrategyError>
run(std::span<const strategy::StrategyMarketEvent> events,
    std::span<const strategy::StrategyExecutionContext> contexts,
    std::optional<strategy::StrategyState> state) {
  if (events.size() != contexts.size()) {
    return std::unexpected(strategy::StrategyError::invalid_argument);
  }

  RunResult result;
  result.decisions.reserve(events.size());
  for (std::size_t index = 0; index < events.size(); ++index) {
    auto step =
        strategy::main(events[index], contexts[index], std::move(state));
    if (!step) {
      return std::unexpected(step.error());
    }

    result.decisions.push_back(std::move(step->decision));
    state = std::move(step->state);
  }

  result.state = state.value_or(strategy::StrategyState{});
  return result;
}

} // namespace nikaido::events_runner
