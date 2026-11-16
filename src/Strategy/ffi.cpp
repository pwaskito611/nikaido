#include "../main.hpp"
#include "Models.hpp"

#include "nikaido_native.h"
#include "shared/numerical/fixed_point.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace {

bool to_fixed(double value, std::int64_t &output) noexcept {
  if (!std::isfinite(value)) {
    return false;
  }

  const auto scaled = std::round(static_cast<long double>(value) *
                                 nikaido::backtest::fixed_point_scale);
  if (scaled <
          static_cast<long double>(std::numeric_limits<std::int64_t>::min()) ||
      scaled >
          static_cast<long double>(std::numeric_limits<std::int64_t>::max())) {
    return false;
  }
  output = static_cast<std::int64_t>(scaled);
  return true;
}

nikaido::strategy::StrategySignal
signal_from_abi(std::int32_t signal) noexcept {
  if (signal == 1) {
    return nikaido::strategy::StrategySignal::long_position;
  }
  if (signal == 2) {
    return nikaido::strategy::StrategySignal::short_position;
  }

  return nikaido::strategy::StrategySignal::none;
}

std::int32_t
status_from_error(nikaido::strategy::StrategyError error) noexcept {
  switch (error) {
  case nikaido::strategy::StrategyError::invalid_argument:
    return NKB_STATUS_INVALID_ARGUMENT;
  case nikaido::strategy::StrategyError::invalid_value:
    return NKB_STATUS_INVALID_VALUE;
  case nikaido::strategy::StrategyError::overflow:
    return NKB_STATUS_OVERFLOW;
  }

  return NKB_STATUS_INTERNAL_ERROR;
}

void copy_timestamp(char *output, std::size_t capacity,
                    const std::string &value) noexcept {
  const auto length = std::min(value.size(), capacity - 1);
  std::memcpy(output, value.data(), length);
  output[length] = '\0';
}

} // namespace

extern "C" {

void nkb_strategy_state_init(NkbStrategyState *state) {
  if (state != nullptr) {
    *state = {};
  }
}

int32_t
nkb_strategy_state_load(NkbStrategyState *state, int32_t has_completed_fast,
                        double completed_fast, int32_t has_completed_slow,
                        double completed_slow, const double *completed_closes,
                        uint64_t completed_close_count,
                        int32_t history_initialized, int32_t pending_signal,
                        const char *open_candle_timestamp,
                        const char *last_processed_close_timestamp) {
  if (state == nullptr ||
      (completed_close_count > 0 && completed_closes == nullptr) ||
      completed_close_count > 200 ||
      (has_completed_fast != 0 && has_completed_fast != 1) ||
      (has_completed_slow != 0 && has_completed_slow != 1) ||
      (history_initialized != 0 && history_initialized != 1) ||
      pending_signal < 0 || pending_signal > 2 ||
      open_candle_timestamp == nullptr ||
      last_processed_close_timestamp == nullptr ||
      std::strlen(open_candle_timestamp) >=
          sizeof(state->open_candle_timestamp) ||
      std::strlen(last_processed_close_timestamp) >=
          sizeof(state->last_processed_close_timestamp)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  *state = {};
  if ((has_completed_fast != 0 &&
       !to_fixed(completed_fast, state->completed_fast)) ||
      (has_completed_slow != 0 &&
       !to_fixed(completed_slow, state->completed_slow))) {
    return NKB_STATUS_INVALID_VALUE;
  }
  for (uint64_t index = 0; index < completed_close_count; ++index) {
    if (!to_fixed(completed_closes[index], state->completed_closes[index])) {
      return NKB_STATUS_INVALID_VALUE;
    }
  }
  state->has_completed_fast = has_completed_fast;
  state->has_completed_slow = has_completed_slow;
  state->completed_close_count = completed_close_count;
  state->history_initialized = history_initialized;
  state->pending_signal = pending_signal;
  std::strncpy(state->open_candle_timestamp, open_candle_timestamp,
               sizeof(state->open_candle_timestamp) - 1);
  std::strncpy(state->last_processed_close_timestamp,
               last_processed_close_timestamp,
               sizeof(state->last_processed_close_timestamp) - 1);

  return NKB_STATUS_OK;
}

int32_t nkb_strategy_step_v2(NkbStrategyState *state,
               const NkbStrategyEvent *input_event,
               const NkbStrategyContext *input_context,
               NkbStrategyDecision *output) {
  try {
  if (state == nullptr || input_event == nullptr || input_context == nullptr ||
    input_event->timestamp == nullptr || output == nullptr ||
    (input_event->previous_close_count > 0 &&
     input_event->previous_closes == nullptr) ||
    input_event->previous_close_count > 100'000'000 ||
    input_event->phase < NKB_PHASE_OPEN ||
    input_event->phase > NKB_PHASE_CLOSE ||
    std::memchr(input_event->timestamp, '\0',
          sizeof(state->open_candle_timestamp)) == nullptr ||
    (input_event->has_previous_candle != 0 &&
     input_event->has_previous_candle != 1) ||
    (input_context->has_active_order != 0 &&
     input_context->has_active_order != 1) ||
    (input_context->related_pair_count > 0 &&
     input_context->related_pairs == nullptr) ||
    (input_context->fundamental_observation_count > 0 &&
     input_context->fundamental_observations == nullptr) ||
    (input_context->cash_flow_count > 0 &&
     input_context->cash_flows == nullptr) ||
    (input_context->news_item_count > 0 &&
     input_context->news_items == nullptr) ||
    input_context->related_pair_count > 100'000 ||
    input_context->fundamental_observation_count > 1'000'000 ||
    input_context->cash_flow_count > 1'000'000 ||
    input_context->news_item_count > 1'000'000 ||
        state->completed_close_count > 200 || state->history_initialized < 0 ||
        state->history_initialized > 1 || state->has_completed_fast < 0 ||
        state->has_completed_fast > 1 || state->has_completed_slow < 0 ||
        state->has_completed_slow > 1 || state->pending_signal < 0 ||
        state->pending_signal > 2 ||
        std::memchr(state->open_candle_timestamp, '\0',
                    sizeof(state->open_candle_timestamp)) == nullptr ||
        std::memchr(state->last_processed_close_timestamp, '\0',
                    sizeof(state->last_processed_close_timestamp)) == nullptr) {
      return NKB_STATUS_INVALID_ARGUMENT;
    }
    if (!std::isfinite(input_event->current_price) ||
        !std::isfinite(input_context->current_capital) ||
        !std::isfinite(input_context->pnl_per_price_unit)) {
      return NKB_STATUS_INVALID_VALUE;
    }

    const auto valid_text = [](const char *value) { return value != nullptr; };
    for (std::uint64_t index = 0;
         index < input_context->related_pair_count; ++index) {
      const auto &pair = input_context->related_pairs[index];
      if (!valid_text(pair.base) || !valid_text(pair.quote) ||
          (pair.has_candle != 0 && pair.has_candle != 1) ||
          (pair.has_candle != 0 &&
           std::memchr(pair.candle.timestamp, '\0',
                       sizeof(pair.candle.timestamp)) == nullptr)) {
        return NKB_STATUS_INVALID_ARGUMENT;
      }
    }
    for (std::uint64_t index = 0;
         index < input_context->fundamental_observation_count; ++index) {
      const auto &observation = input_context->fundamental_observations[index];
      if (!valid_text(observation.fundamental_name) ||
          !valid_text(observation.category) || !valid_text(observation.code) ||
          !valid_text(observation.name) || !valid_text(observation.value_json)) {
        return NKB_STATUS_INVALID_ARGUMENT;
      }
    }
    for (std::uint64_t index = 0; index < input_context->cash_flow_count;
         ++index) {
      const auto &flow = input_context->cash_flows[index];
      if (!valid_text(flow.event_type) || !valid_text(flow.status) ||
          !valid_text(flow.source) ||
          (flow.has_announced_at != 0 && flow.has_announced_at != 1) ||
          (flow.has_ex_date != 0 && flow.has_ex_date != 1) ||
          (flow.has_record_date != 0 && flow.has_record_date != 1) ||
          (flow.has_payable_at != 0 && flow.has_payable_at != 1)) {
        return NKB_STATUS_INVALID_ARGUMENT;
      }
    }
    for (std::uint64_t index = 0; index < input_context->news_item_count;
         ++index) {
      const auto &item = input_context->news_items[index];
      if (!valid_text(item.source) || !valid_text(item.title) ||
          !valid_text(item.content) || !valid_text(item.assessment_method)) {
        return NKB_STATUS_INVALID_ARGUMENT;
      }
    }
    if (input_context->has_active_order != 0 &&
        input_context->active_order.is_closed != 0 &&
        input_context->active_order.is_closed != 1) {
      return NKB_STATUS_INVALID_ARGUMENT;
    }

    nikaido::strategy::StrategyState current_state;
    if (state->has_completed_fast != 0) {
      current_state.completed_fast = state->completed_fast;
    }
    if (state->has_completed_slow != 0) {
      current_state.completed_slow = state->completed_slow;
    }
    current_state.completed_closes.assign(state->completed_closes,
                                          state->completed_closes +
                                              state->completed_close_count);
    current_state.history_initialized = state->history_initialized != 0;
    current_state.pending_signal = signal_from_abi(state->pending_signal);
    current_state.open_candle_timestamp = state->open_candle_timestamp;
    current_state.last_processed_close_timestamp =
        state->last_processed_close_timestamp;

    const auto &event_input = *input_event;
    nikaido::strategy::StrategyMarketEvent event{
      static_cast<nikaido::strategy::IntrabarPhase>(event_input.phase),
      event_input.timestamp,
      event_input.current_price,
      event_input.current_bid,
      event_input.current_ask,
      std::nullopt,
      std::span(event_input.previous_closes,
            static_cast<std::size_t>(event_input.previous_close_count)),
    };
    if (event_input.has_previous_candle != 0) {
      event.previous_candle = nikaido::strategy::PreviousCandle{
        event_input.previous_low,
        event_input.previous_high,
        event_input.previous_bid_low,
        event_input.previous_ask_high,
      };
    }

    std::optional<nikaido::strategy::StrategyActiveOrder> active_order;
    if (input_context->has_active_order != 0) {
      active_order = input_context->active_order;
    }

    const nikaido::strategy::StrategyExecutionContext execution_context{
      input_context->current_capital,
      input_context->pnl_per_price_unit,
      active_order,
      std::span(input_context->related_pairs,
                static_cast<std::size_t>(input_context->related_pair_count)),
      std::span(input_context->fundamental_observations,
                static_cast<std::size_t>(
                    input_context->fundamental_observation_count)),
      std::span(input_context->cash_flows,
                static_cast<std::size_t>(input_context->cash_flow_count)),
      std::span(input_context->news_items,
                static_cast<std::size_t>(input_context->news_item_count)),
    };
    const auto result = nikaido::strategy::main(
      event, execution_context, std::move(current_state));
    if (!result) {
      return status_from_error(result.error());
    }

    const auto &next_state = result->state;
    *state = {};
    state->has_completed_fast = next_state.completed_fast.has_value();
    state->completed_fast = next_state.completed_fast.value_or(0);
    state->has_completed_slow = next_state.completed_slow.has_value();
    state->completed_slow = next_state.completed_slow.value_or(0);
    state->completed_close_count = next_state.completed_closes.size();
    std::copy(next_state.completed_closes.begin(),
              next_state.completed_closes.end(), state->completed_closes);
    state->history_initialized = next_state.history_initialized;
    state->pending_signal = static_cast<int32_t>(next_state.pending_signal);
    copy_timestamp(state->open_candle_timestamp,
                   sizeof(state->open_candle_timestamp),
                   next_state.open_candle_timestamp);
    copy_timestamp(state->last_processed_close_timestamp,
                   sizeof(state->last_processed_close_timestamp),
                   next_state.last_processed_close_timestamp);

    *output = {};
    output->signal = static_cast<int32_t>(result->decision.signal);
    if (result->decision.stop_loss.has_value()) {
      output->has_stop_loss = 1;
      output->stop_loss = *result->decision.stop_loss;
    }
    if (result->decision.take_profit.has_value()) {
      output->has_take_profit = 1;
      output->take_profit = *result->decision.take_profit;
    }
    if (result->decision.quantity.has_value()) {
      output->has_quantity = 1;
      output->quantity = *result->decision.quantity;
    }

    return NKB_STATUS_OK;
  } catch (...) {
    return NKB_STATUS_INTERNAL_ERROR;
  }
}

int32_t nkb_strategy_step(NkbStrategyState *state, int32_t phase,
                          const char *timestamp, double current_price,
                          double current_bid, double current_ask,
                          int32_t has_previous_candle, double previous_low,
                          double previous_high, double previous_bid_low,
                          double previous_ask_high,
                          const double *previous_closes,
                          uint64_t previous_close_count,
                          double current_capital,
                          double pnl_per_price_unit,
                          NkbStrategyDecision *output) {
  const NkbStrategyEvent event{
      phase,
      timestamp,
      current_price,
      current_bid,
      current_ask,
      has_previous_candle,
      previous_low,
      previous_high,
      previous_bid_low,
      previous_ask_high,
      previous_closes,
      previous_close_count,
  };
  const NkbStrategyContext context{
      .current_capital = current_capital,
      .pnl_per_price_unit = pnl_per_price_unit,
      .has_active_order = 0,
      .active_order = {},
        .related_pairs = nullptr,
        .related_pair_count = 0,
        .fundamental_observations = nullptr,
        .fundamental_observation_count = 0,
        .cash_flows = nullptr,
        .cash_flow_count = 0,
        .news_items = nullptr,
        .news_item_count = 0,
  };
  return nkb_strategy_step_v2(state, &event, &context, output);
}

} // extern "C"
