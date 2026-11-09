#include "modules/events-runner/Process/EventsRunner.hpp"

#include <cassert>
#include <limits>
#include <vector>

int main() {
  using namespace nikaido::strategy;
  const auto missing = std::numeric_limits<double>::quiet_NaN();

  StrategyMarketEvent close_event{
      IntrabarPhase::close,
      "2026-01-01 00:00:00.000000",
      130.0,
      missing,
      missing,
      std::nullopt,
      {},
  };
  for (int index = 0; index < 200; ++index) {
    close_event.previous_closes.push_back(120.0 -
                                          static_cast<double>(index) * 0.1);
  }

  const StrategyMarketEvent open_event{
      IntrabarPhase::open,
      "2026-01-01 00:01:00.000000",
      130.0,
      130.0,
      130.0,
      PreviousCandle{129.0, 131.0, 129.0, 131.0},
      {},
  };
  const std::vector<StrategyMarketEvent> events{close_event, open_event};
  const std::vector<StrategyExecutionContext> contexts{
      {10000.0, 1.0},
      {20000.0, 1.0},
  };

  const auto result = nikaido::events_runner::run(events, contexts);
  assert(result.has_value());
  assert(result->decisions.size() == events.size());
  assert(result->decisions[0].signal == StrategySignal::none);
  assert(result->decisions[1].signal == StrategySignal::long_position);
  assert(result->decisions[1].quantity == 20000000000LL);

  const auto invalid_result = nikaido::events_runner::run(
      events, std::span<const StrategyExecutionContext>{});
  assert(!invalid_result);
  assert(invalid_result.error() == StrategyError::invalid_argument);

  return 0;
}
