#include "nikaido_strategy_plugin.h"

#include <cstdint>
#include <cstring>
#include <string_view>

namespace {

std::uint32_t checks{};

bool timestamp_is(const char *timestamp, std::string_view expected) {
  return timestamp != nullptr &&
         std::string_view(timestamp).substr(0, expected.size()) == expected;
}

bool related_timestamp_is(const NkbStrategyRelatedPair &pair,
                          std::string_view expected) {
  return pair.has_candle != 0 &&
         std::string_view(pair.candle.timestamp).substr(0, expected.size()) ==
             expected;
}

void initialize_state(NkbStrategyState *state) {
  if (state != nullptr) {
    *state = {};
  }
}

int32_t load_state(NkbStrategyState *state, int32_t, double, int32_t, double,
                   const double *, uint64_t, int32_t, int32_t, const char *,
                   const char *) {
  if (state == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  initialize_state(state);
  return NKB_STATUS_OK;
}

int32_t evaluate(NkbStrategyState *, const NkbStrategyEvent *event,
                 const NkbStrategyContext *context,
                 NkbStrategyDecision *output) {
  if (event == nullptr || context == nullptr || output == nullptr ||
      event->timestamp == nullptr || context->related_pair_count != 1) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  for (uint64_t index = 0; index < context->related_pair_count; ++index) {
    const auto &pair = context->related_pairs[index];
    if (pair.has_candle != 0 &&
        std::string_view(pair.candle.timestamp).substr(0, 19) >=
            std::string_view(event->timestamp).substr(0, 19)) {
      return NKB_STATUS_INVALID_VALUE;
    }
  }
  for (uint64_t index = 0; index < context->fundamental_observation_count;
       ++index) {
    const auto &observation = context->fundamental_observations[index];
    if (observation.visible_at_timestamp_micros > 0 &&
        observation.visible_at_timestamp_micros >
            (timestamp_is(event->timestamp, "2024-01-03 10:00:00")
                 ? 1'704'276'000'000'000LL
             : timestamp_is(event->timestamp, "2024-01-03 11:00:00")
                 ? 1'704'279'600'000'000LL
                 : 0)) {
      return NKB_STATUS_INVALID_VALUE;
    }
  }
  for (uint64_t index = 0; index < context->news_item_count; ++index) {
    const auto &item = context->news_items[index];
    if (item.available_at_timestamp_micros >
            (timestamp_is(event->timestamp, "2024-01-03 10:00:00")
                 ? 1'704'276'000'000'000LL
             : timestamp_is(event->timestamp, "2024-01-03 11:00:00")
                 ? 1'704'279'600'000'000LL
                 : 0) ||
        item.published_at_timestamp_micros >
            (timestamp_is(event->timestamp, "2024-01-03 10:00:00")
                 ? 1'704'276'000'000'000LL
             : timestamp_is(event->timestamp, "2024-01-03 11:00:00")
                 ? 1'704'279'600'000'000LL
                 : 0)) {
      return NKB_STATUS_INVALID_VALUE;
    }
  }
  for (uint64_t index = 0; index < context->cash_flow_count; ++index) {
    const auto &flow = context->cash_flows[index];
    if (flow.visible_at_timestamp_micros >
        (timestamp_is(event->timestamp, "2024-01-03 10:00:00")
             ? 1'704'276'000'000'000LL
         : timestamp_is(event->timestamp, "2024-01-03 11:00:00")
             ? 1'704'279'600'000'000LL
             : 0)) {
      return NKB_STATUS_INVALID_VALUE;
    }
  }

  const auto at_ten = timestamp_is(event->timestamp, "2024-01-03 10:00:00");
  const auto at_eleven = timestamp_is(event->timestamp, "2024-01-03 11:00:00");
  if (at_ten && event->phase == NKB_PHASE_OPEN) {
    if (context->has_active_order != 0 ||
        context->fundamental_observation_count != 1 ||
        context->news_item_count != 1 || context->cash_flow_count != 1 ||
        !related_timestamp_is(context->related_pairs[0],
                              "2024-01-03 08:00:00")) {
      return NKB_STATUS_INVALID_VALUE;
    }
    checks |= 1;
    *output = {};
    output->signal = 1;
    output->has_quantity = 1;
    output->quantity = 100'000'000;
    output->has_stop_loss = 1;
    output->stop_loss = 50'000'000;
    output->has_take_profit = 1;
    output->take_profit = 200'000'000;
    return NKB_STATUS_OK;
  }

  if (at_ten && event->phase == NKB_PHASE_LOW) {
    if (context->has_active_order == 0 || context->active_order.id != 1 ||
        context->active_order.entry_status != NKB_RUNTIME_ENTRY_FILLED ||
        context->active_order.remaining_position_size <= 0.0) {
      return NKB_STATUS_INVALID_VALUE;
    }
    checks |= 2;
  }

  if (at_eleven && event->phase == NKB_PHASE_OPEN) {
    if (context->has_active_order == 0 ||
        context->fundamental_observation_count != 2 ||
        context->news_item_count != 1 || context->cash_flow_count != 2 ||
        !related_timestamp_is(context->related_pairs[0],
                              "2024-01-03 10:00:00")) {
      return NKB_STATUS_INVALID_VALUE;
    }
    checks |= 4;
  }

  *output = {};
  return NKB_STATUS_OK;
}

} // namespace

extern "C" {

NIKAIDO_NATIVE_API const NkbStrategyPluginApiV2 *
nkb_strategy_plugin_v2(uint32_t host_abi_version) {
  static const NkbStrategyPluginApiV2 api{
      .abi_version = NKB_STRATEGY_PLUGIN_ABI_VERSION,
      .struct_size = sizeof(NkbStrategyPluginApiV2),
      .identifier = "context-test",
      .strategy_version = 1,
      .version = "1.0.0",
      .initialize_state = initialize_state,
      .load_state = load_state,
      .evaluate = evaluate,
  };
  return host_abi_version == NKB_STRATEGY_PLUGIN_ABI_VERSION ? &api : nullptr;
}

NIKAIDO_NATIVE_API void nkb_strategy_context_test_reset(void) { checks = 0; }

NIKAIDO_NATIVE_API uint32_t nkb_strategy_context_test_checks(void) {
  return checks;
}

} // extern "C"