#include "nikaido_native.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

constexpr std::int64_t minute_micros = 60'000'000;

NkbBacktestRuntimeConfig config(std::int64_t from, std::int64_t to) {
  NkbBacktestRuntimeConfig value{};
  value.from_timestamp_micros = from;
  value.to_timestamp_micros = to;
  value.active_from_minute = 0;
  value.active_until_minute = 1439;
  value.initial_capital = 10'000.0;
  value.quantity_step = 1.0;
  value.minimum_quantity = 1.0;
  value.quantity_multiplier = 1.0;
  value.pnl_per_price_unit = 1.0;
  value.partial_fill_ratio = 1.0;
  value.max_participation_rate = 0.1;
  value.pip_size = 0.0001;
  value.maximum_slippage = 10.0;
  value.trade_cost_methods[5] = 3;
  value.trade_cost_methods[6] = 3;
  return value;
}

std::vector<NkbBacktestInputCandle> candles() {
  constexpr std::size_t count = 250;
  std::vector<NkbBacktestInputCandle> result(count);
  for (std::size_t index = 0; index < count; ++index) {
    const auto close = index < 205 ? 100.0 - static_cast<double>(index) * 0.05
                       : index == 205
                           ? 110.0
                           : 110.0 + static_cast<double>(index - 205) * 2.0;
    auto &candle = result[index];
    candle.candle = NkbCandle{
        .open = close - 0.05,
        .high = close + 0.1,
        .low = close - 0.1,
        .close = close,
        .bid_open = NAN,
        .bid_high = NAN,
        .bid_low = NAN,
        .bid_close = NAN,
        .ask_open = NAN,
        .ask_high = NAN,
        .ask_low = NAN,
        .ask_close = NAN,
        .volume = 700.0,
        .volume_type = 1,
    };
    const auto absolute_minutes =
        static_cast<std::int64_t>(index) * minute_micros;
    candle.timestamp_micros = 1'798'000'000'000'000 + absolute_minutes;
    std::snprintf(candle.timestamp, sizeof(candle.timestamp),
                  "2026-12-01 %02u:%02u:00.000000",
                  static_cast<unsigned>((index / 60) % 24),
                  static_cast<unsigned>(index % 60));
  }
  return result;
}

} // namespace

int main() {
  const auto input = candles();
  const auto event_capacity = input.size() * 7;
  std::vector<NkbBacktestRuntimeDecision> decisions(event_capacity);
  std::vector<NkbBacktestRuntimeOrder> orders(event_capacity);
  std::vector<NkbBacktestRuntimeFill> fills(event_capacity * 2);
  NkbBacktestRuntimeResult result{};
  auto runtime_config =
      config(input.front().timestamp_micros, input.back().timestamp_micros);
  NkbStrategyState state{};
  nkb_strategy_state_init(&state);

  assert(nkb_backtest_run_v1(
             input.data(), input.size(), &runtime_config, nullptr, 0, &state,
             decisions.data(), decisions.size(), orders.data(), orders.size(),
             fills.data(), fills.size(), nullptr, 0, &result) == NKB_STATUS_OK);
  assert(result.processed_event_count == event_capacity);
  assert(result.order_count > 0);
  assert(result.fill_count >= 2);
  assert(result.ending_capital > result.initial_capital);
  const auto base_profit_loss = result.realized_profit_loss;
  bool found_closed_order = false;
  std::size_t first_entry_event = 0;
  for (std::size_t index = 0; index < event_capacity; ++index) {
    if (decisions[index].entry_status != 0 && first_entry_event == 0) {
      first_entry_event = index;
    }
  }
  for (std::size_t index = 0; index < result.order_count; ++index) {
    found_closed_order = found_closed_order || orders[index].is_closed != 0;
  }
  assert(found_closed_order);
  assert(first_entry_event > 0);
  assert(decisions[first_entry_event].is_active == 1);
  const auto entry_candle_index = first_entry_event / 7;

  auto schedule_config = runtime_config;
  const auto entry_minute = static_cast<std::int32_t>(
      (entry_candle_index / 60) * 60 + entry_candle_index % 60);
  schedule_config.active_from_minute = entry_minute;
  schedule_config.active_until_minute = entry_minute;
  nkb_strategy_state_init(&state);
  result = {};
  assert(nkb_backtest_run_v1(
             input.data(), input.size(), &schedule_config, nullptr, 0, &state,
             decisions.data(), decisions.size(), orders.data(), orders.size(),
             fills.data(), fills.size(), nullptr, 0, &result) == NKB_STATUS_OK);
  found_closed_order = false;
  for (std::size_t index = 0; index < result.order_count; ++index) {
    found_closed_order = found_closed_order || orders[index].is_closed != 0;
  }
  assert(found_closed_order);

  auto cost_config = runtime_config;
  cost_config.trade_costs_enabled = 1;
  cost_config.trade_cost_rates[0] = 1.0;
  cost_config.trade_cost_component_enabled[0] = 1;
  cost_config.trade_cost_applies_to[0] = 0;
  nkb_strategy_state_init(&state);
  result = {};
  assert(nkb_backtest_run_v1(
             input.data(), input.size(), &cost_config, nullptr, 0, &state,
             decisions.data(), decisions.size(), orders.data(), orders.size(),
             fills.data(), fills.size(), nullptr, 0, &result) == NKB_STATUS_OK);
  assert(std::abs(result.total_trade_costs - 2.0) < 1e-8);

  auto partial_config = runtime_config;
  partial_config.partial_fill_enabled = 1;
  partial_config.partial_fill_mode = 0;
  partial_config.partial_fill_ratio = 0.5;
  nkb_strategy_state_init(&state);
  result = {};
  assert(nkb_backtest_run_v1(
             input.data(), input.size(), &partial_config, nullptr, 0, &state,
             decisions.data(), decisions.size(), orders.data(), orders.size(),
             fills.data(), fills.size(), nullptr, 0, &result) == NKB_STATUS_OK);
  bool found_multifill_order = false;
  for (std::size_t index = 0; index < result.order_count; ++index) {
    found_multifill_order =
        found_multifill_order || orders[index].fill_count >= 3;
  }
  assert(found_multifill_order);

  auto slippage_config = runtime_config;
  slippage_config.slippage_enabled = 1;
  slippage_config.slippage_mode = 0;
  slippage_config.fixed_slippage = 1.0;
  slippage_config.pip_size = 0.01;
  nkb_strategy_state_init(&state);
  result = {};
  assert(nkb_backtest_run_v1(
             input.data(), input.size(), &slippage_config, nullptr, 0, &state,
             decisions.data(), decisions.size(), orders.data(), orders.size(),
             fills.data(), fills.size(), nullptr, 0, &result) == NKB_STATUS_OK);
  assert(result.realized_profit_loss < base_profit_loss);

  const auto ex_date =
      input[entry_candle_index].timestamp_micros + minute_micros;
  const NkbBacktestCashFlow cash_flow{
      .id = 41,
      .event_type = 1,
      .status = 1,
      .has_ex_date = 1,
      .ex_date_timestamp_micros = ex_date,
      .available_timestamp_micros = input[entry_candle_index].timestamp_micros,
      .amount_per_unit = 0.5,
  };
  runtime_config.cash_flows_enabled = 1;
  nkb_strategy_state_init(&state);
  result = {};
  assert(nkb_backtest_run_v1(input.data(), input.size(), &runtime_config,
                             &cash_flow, 1, &state, decisions.data(),
                             decisions.size(), orders.data(), orders.size(),
                             fills.data(), fills.size(), nullptr, 0,
                             &result) == NKB_STATUS_INVALID_ARGUMENT);

  std::vector<NkbBacktestRuntimeCashFlow> cash_flow_events(1);
  nkb_strategy_state_init(&state);
  result = {};
  assert(nkb_backtest_run_v1(
             input.data(), input.size(), &runtime_config, &cash_flow, 1, &state,
             decisions.data(), decisions.size(), orders.data(), orders.size(),
             fills.data(), fills.size(), cash_flow_events.data(),
             cash_flow_events.size(), &result) == NKB_STATUS_OK);
  assert(result.cash_flow_count == 1);
  assert(result.total_cash_flows > 0.0);
  assert(cash_flow_events[0].event_id == 41);
  assert(std::abs(result.ending_capital - result.initial_capital -
                  result.realized_profit_loss - result.total_cash_flows) <
         1e-8);

  return 0;
}
