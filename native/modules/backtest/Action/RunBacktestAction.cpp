#include "RunBacktestAction.hpp"

#include "modules/backtest/Process/BacktestRuntime.hpp"

namespace nikaido::backtest {

std::int32_t run_action(const NkbApiRequest &request,
                        NkbApiResponse &response) {
  if (request.input_size != sizeof(NkbApiBacktestRunInput) ||
      response.output_capacity < sizeof(NkbApiBacktestRunOutput)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto &input =
      *static_cast<const NkbApiBacktestRunInput *>(request.input);
  auto &output = *static_cast<NkbApiBacktestRunOutput *>(response.output);
  if (input.config == nullptr || output.result == nullptr ||
      (input.candle_count > 0 &&
       (input.candles == nullptr || output.decisions == nullptr ||
        output.orders == nullptr || output.fills == nullptr)) ||
      (input.cash_flow_count > 0 &&
       (input.cash_flows == nullptr || output.cash_flow_events == nullptr))) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  NkbStrategyState strategy_state{};
  const auto status = run_backtest(
      input.candles, input.candle_count, input.config, input.cash_flows,
      input.cash_flow_count, &strategy_state, output.decisions,
      output.decision_capacity, output.orders, output.order_capacity,
      output.fills, output.fill_capacity, output.cash_flow_events,
      output.cash_flow_event_capacity, output.result);
  if (status == NKB_STATUS_OK) {
    response.output_size = sizeof(NkbApiBacktestRunOutput);
  }
  return status;
}

} // namespace nikaido::backtest
