#include "main.hpp"

#include "Strategy/Indicators.hpp"
#include "Strategy/RiskSizing.hpp"

#include <cmath>
#include <utility>

namespace nikaido::strategy {
namespace {

bool valid_state(const StrategyState &state) noexcept {
  return state.completed_closes.size() <= 200 &&
         state.open_candle_timestamp.size() < 32 &&
         state.last_processed_close_timestamp.size() < 32;
}

} // namespace

// This is an illustrative strategy example. Implement your own strategy here.
std::expected<StrategyExecutionResult, StrategyError>
main(const StrategyMarketEvent &event, const StrategyExecutionContext &context,
     std::optional<StrategyState> previous_state) {
  if (event.timestamp.empty() || event.timestamp.size() >= 32 ||
      event.phase < IntrabarPhase::open || event.phase > IntrabarPhase::close) {
    return std::unexpected(StrategyError::invalid_argument);
  }
  if (!std::isfinite(event.current_price)) {
    return std::unexpected(StrategyError::invalid_value);
  }

  StrategyState state = previous_state.value_or(StrategyState{});
  if (!valid_state(state)) {
    return std::unexpected(StrategyError::invalid_argument);
  }
  if (!state.history_initialized) {
    auto initialized = initialize_history(event.previous_closes);
    if (!initialized) {
      return std::unexpected(initialized.error());
    }
    state = std::move(*initialized);
  }

  StrategyDecision decision;
  if (event.phase == IntrabarPhase::open) {
    state.open_candle_timestamp = event.timestamp;
    const auto pending_signal = state.pending_signal;
    state.pending_signal = StrategySignal::none;
    if (pending_signal == StrategySignal::long_position ||
        pending_signal == StrategySignal::short_position) {
      auto entry = calculate_entry(event, context, pending_signal);
      if (!entry) {
        return std::unexpected(entry.error());
      }
      decision = std::move(*entry);
    }
    return StrategyExecutionResult{decision, std::move(state)};
  }

  if (event.phase != IntrabarPhase::close ||
      (!state.open_candle_timestamp.empty() &&
       state.open_candle_timestamp != event.timestamp) ||
      state.last_processed_close_timestamp == event.timestamp) {
    return StrategyExecutionResult{decision, std::move(state)};
  }

  auto close_analysis = analyze_close(state, event.current_price);
  if (!close_analysis) {
    return std::unexpected(close_analysis.error());
  }
  state.last_processed_close_timestamp = event.timestamp;
  state.completed_fast = close_analysis->fast_ema;
  state.completed_slow = close_analysis->slow_ema;
  state.pending_signal = close_analysis->pending_signal;
  append_close(state, close_analysis->close);

  return StrategyExecutionResult{decision, std::move(state)};
}

} // namespace nikaido::strategy
