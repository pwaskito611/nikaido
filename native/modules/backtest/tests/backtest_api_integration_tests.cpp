#include "nikaido/api.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <vector>

namespace {

constexpr std::size_t candle_count = 250;
constexpr std::size_t events_per_candle = 7;
constexpr std::int64_t minute_micros = 60'000'000;
constexpr std::int64_t first_timestamp_micros = 1'798'000'000'000'000;

std::vector<NkbBacktestInputCandle> make_candles() {
  std::vector<NkbBacktestInputCandle> result(candle_count);
  for (std::size_t index = 0; index < result.size(); ++index) {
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
    candle.timestamp_micros = first_timestamp_micros +
                              static_cast<std::int64_t>(index) * minute_micros;
    std::snprintf(candle.timestamp, sizeof(candle.timestamp),
                  "2026-12-01 %02u:%02u:00.000000",
                  static_cast<unsigned>(index / 60),
                  static_cast<unsigned>(index % 60));
  }
  return result;
}

NkbBacktestRuntimeConfig
make_config(const std::vector<NkbBacktestInputCandle> &candles) {
  NkbBacktestRuntimeConfig config{};
  config.from_timestamp_micros = candles.front().timestamp_micros;
  config.to_timestamp_micros = candles.back().timestamp_micros;
  config.active_until_minute = 1439;
  config.initial_capital = 10'000.0;
  config.quantity_step = 1.0;
  config.minimum_quantity = 1.0;
  config.quantity_multiplier = 1.0;
  config.pnl_per_price_unit = 1.0;
  config.partial_fill_ratio = 0.5;
  config.max_participation_rate = 0.1;
  config.pip_size = 0.01;
  config.maximum_slippage = 10.0;
  config.trade_cost_methods[5] = 3;
  config.trade_cost_methods[6] = 3;
  return config;
}

struct RunResult {
  std::vector<NkbBacktestRuntimeDecision> decisions;
  std::vector<NkbBacktestRuntimeOrder> orders;
  std::vector<NkbBacktestRuntimeFill> fills;
  std::vector<NkbBacktestRuntimeCashFlow> cash_flow_events;
  NkbBacktestRuntimeResult summary{};
  std::uint64_t output_size{};
  std::int32_t status{};
};

RunResult execute(const std::vector<NkbBacktestInputCandle> &candles,
                  const NkbBacktestRuntimeConfig &config,
                  const std::vector<NkbBacktestCashFlow> &cash_flows = {}) {
  const auto event_capacity = candles.size() * events_per_candle;
  RunResult result{
      .decisions = std::vector<NkbBacktestRuntimeDecision>(event_capacity),
      .orders = std::vector<NkbBacktestRuntimeOrder>(candles.size()),
      .fills = std::vector<NkbBacktestRuntimeFill>(event_capacity * 2),
      .cash_flow_events =
          std::vector<NkbBacktestRuntimeCashFlow>(cash_flows.size()),
  };
  const NkbApiBacktestRunInput input{
      candles.data(),
      static_cast<std::uint64_t>(candles.size()),
      &config,
      cash_flows.empty() ? nullptr : cash_flows.data(),
      static_cast<std::uint64_t>(cash_flows.size()),
  };
  NkbApiBacktestRunOutput output{
      result.decisions.data(),
      static_cast<std::uint64_t>(result.decisions.size()),
      result.orders.data(),
      static_cast<std::uint64_t>(result.orders.size()),
      result.fills.data(),
      static_cast<std::uint64_t>(result.fills.size()),
      result.cash_flow_events.empty() ? nullptr
                                      : result.cash_flow_events.data(),
      static_cast<std::uint64_t>(result.cash_flow_events.size()),
      &result.summary,
  };
  const NkbApiRequest request{
      NKB_API_VERSION, NKB_API_MODULE_BACKTEST, NKB_API_OPERATION_RUN,
      &input,          sizeof(input),
  };
  NkbApiResponse response{NKB_STATUS_OK, &output, sizeof(output), 0};
  result.status = nikaido_execute(&request, &response);
  result.output_size = response.output_size;
  return result;
}

} // namespace

int main() {
  const auto candles = make_candles();
  const auto config = make_config(candles);
  const auto first = execute(candles, config);
  assert(first.status == NKB_STATUS_OK);
  assert(first.output_size == sizeof(NkbApiBacktestRunOutput));
  assert(first.summary.processed_event_count ==
         candles.size() * events_per_candle);
  assert(first.summary.order_count > 0);
  assert(first.summary.order_count <= first.orders.size());
  assert(first.summary.fill_count >= first.summary.order_count);
  assert(first.summary.fill_count <= first.fills.size());
  assert(first.summary.ending_capital > first.summary.initial_capital);
  assert(first.summary.total_trade_costs == 0.0);
  assert(std::none_of(first.decisions.begin(),
                      first.decisions.begin() + 200 * events_per_candle,
                      [](const NkbBacktestRuntimeDecision &decision) {
                        return decision.signal != 0;
                      }));
  for (std::size_t index = 0; index < first.summary.processed_event_count;
       ++index) {
    const auto &decision = first.decisions[index];
    assert(decision.phase >= NKB_PHASE_OPEN &&
           decision.phase <= NKB_PHASE_CLOSE);
    assert(decision.is_active == 1);
    assert(std::string_view(decision.timestamp) ==
           candles[index / events_per_candle].timestamp);
  }
  assert(std::abs(first.summary.ending_capital -
                  (first.summary.initial_capital +
                   first.summary.realized_profit_loss +
                   first.summary.total_cash_flows)) < 1e-8);

  auto partial_config = config;
  partial_config.partial_fill_enabled = 1;
  const auto partial_fill_run = execute(candles, partial_config);
  assert(partial_fill_run.status == NKB_STATUS_OK);
  bool found_partial_order = false;
  for (std::size_t index = 0; index < partial_fill_run.summary.order_count;
       ++index) {
    found_partial_order =
        found_partial_order || partial_fill_run.orders[index].fill_count > 2;
  }
  assert(found_partial_order);
  for (std::size_t index = 0; index < partial_fill_run.summary.fill_count;
       ++index) {
    const auto &fill = partial_fill_run.fills[index];
    assert(fill.quantity > 0.0);
    assert(std::any_of(
        partial_fill_run.orders.begin(),
        partial_fill_run.orders.begin() +
            static_cast<std::ptrdiff_t>(partial_fill_run.summary.order_count),
        [&fill](const NkbBacktestRuntimeOrder &order) {
          return order.id == fill.order_id;
        }));
  }

  auto cost_config = config;
  cost_config.trade_costs_enabled = 1;
  cost_config.trade_cost_rates[0] = 1.0;
  cost_config.trade_cost_component_enabled[0] = 1;
  const auto cost_run = execute(candles, cost_config);
  assert(cost_run.status == NKB_STATUS_OK);
  assert(cost_run.summary.total_trade_costs > 0.0);

  auto slippage_config = config;
  slippage_config.slippage_enabled = 1;
  slippage_config.slippage_mode = 0;
  slippage_config.fixed_slippage = 1.0;
  const auto slippage_run = execute(candles, slippage_config);
  assert(slippage_run.status == NKB_STATUS_OK);
  assert(slippage_run.summary.realized_profit_loss <
         first.summary.realized_profit_loss);

  const auto repeated = execute(candles, config);
  assert(repeated.status == NKB_STATUS_OK);
  assert(repeated.summary.processed_event_count ==
         first.summary.processed_event_count);
  assert(repeated.summary.order_count == first.summary.order_count);
  assert(repeated.summary.fill_count == first.summary.fill_count);
  assert(repeated.summary.ending_capital == first.summary.ending_capital);
  assert(repeated.summary.realized_profit_loss ==
         first.summary.realized_profit_loss);
  assert(repeated.summary.total_trade_costs == first.summary.total_trade_costs);

  std::size_t entry_candle = candles.size();
  for (std::size_t index = 0; index < first.summary.processed_event_count;
       ++index) {
    if (first.decisions[index].entry_status != 0) {
      entry_candle = index / events_per_candle;
      break;
    }
  }
  assert(entry_candle < candles.size() - 1);

  auto cash_flow_config = config;
  cash_flow_config.cash_flows_enabled = 1;
  const NkbBacktestCashFlow cash_flow{
      .id = 41,
      .event_type = 1,
      .status = 1,
      .has_ex_date = 1,
      .ex_date_timestamp_micros = candles[entry_candle + 1].timestamp_micros,
      .available_timestamp_micros = candles[entry_candle].timestamp_micros,
      .amount_per_unit = 0.5,
  };
  const auto with_cash_flow = execute(candles, cash_flow_config, {cash_flow});
  assert(with_cash_flow.status == NKB_STATUS_OK);
  assert(with_cash_flow.summary.cash_flow_count == 1);
  assert(with_cash_flow.cash_flow_events[0].event_id == cash_flow.id);
  assert(with_cash_flow.cash_flow_events[0].amount > 0.0);
  assert(std::abs(with_cash_flow.summary.ending_capital -
                  (with_cash_flow.summary.initial_capital +
                   with_cash_flow.summary.realized_profit_loss +
                   with_cash_flow.summary.total_cash_flows)) < 1e-8);

  NkbApiBacktestRunInput input{
      candles.data(),
      static_cast<std::uint64_t>(candles.size()),
      &config,
      nullptr,
      0,
  };
  auto output = NkbApiBacktestRunOutput{
      nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0, nullptr,
  };
  NkbApiRequest request{NKB_API_VERSION, NKB_API_MODULE_BACKTEST,
                        NKB_API_OPERATION_RUN, &input, sizeof(input)};
  NkbApiResponse response{NKB_STATUS_OK, &output, sizeof(output), 99};
  assert(nikaido_execute(&request, &response) == NKB_STATUS_INVALID_ARGUMENT);
  assert(response.output_size == 0);

  RunResult error_buffers{};
  error_buffers.decisions.resize(candles.size() * events_per_candle);
  error_buffers.orders.resize(candles.size());
  error_buffers.fills.resize(candles.size() * events_per_candle * 2);
  output = NkbApiBacktestRunOutput{
      error_buffers.decisions.data(),
      static_cast<std::uint64_t>(error_buffers.decisions.size()),
      error_buffers.orders.data(),
      static_cast<std::uint64_t>(error_buffers.orders.size()),
      error_buffers.fills.data(),
      static_cast<std::uint64_t>(error_buffers.fills.size()),
      nullptr,
      0,
      &error_buffers.summary,
  };
  response.output_capacity = sizeof(output) - 1;
  assert(nikaido_execute(&request, &response) == NKB_STATUS_INVALID_ARGUMENT);
  assert(response.output_size == 0);

  response.output_capacity = sizeof(output);
  request.input_size = sizeof(input) - 1;
  response.output_size = 99;
  assert(nikaido_execute(&request, &response) == NKB_STATUS_INVALID_ARGUMENT);
  assert(response.output_size == 0);

  request.input_size = sizeof(input);
  auto invalid_config = config;
  invalid_config.active_until_minute = 1440;
  input.config = &invalid_config;
  assert(nikaido_execute(&request, &response) == NKB_STATUS_INVALID_VALUE);
  assert(response.output_size == 0);

  auto out_of_order_candles = candles;
  out_of_order_candles[1].timestamp_micros =
      out_of_order_candles[0].timestamp_micros - minute_micros;
  input.candles = out_of_order_candles.data();
  input.config = &config;
  assert(nikaido_execute(&request, &response) == NKB_STATUS_INVALID_ARGUMENT);
  assert(response.output_size == 0);

  auto malformed_candles = candles;
  std::snprintf(malformed_candles[0].timestamp,
                sizeof(malformed_candles[0].timestamp), "not-a-timestamp");
  input.candles = malformed_candles.data();
  assert(nikaido_execute(&request, &response) == NKB_STATUS_INVALID_VALUE);
  assert(response.output_size == 0);

  return 0;
}
