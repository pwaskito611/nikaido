#include "nikaido/api.h"

#include <cassert>
#include <cmath>
#include <cstdio>

int main() {
  NkbBacktestInputCandle candle{};
  candle.candle = NkbCandle{
      .open = 10.0,
      .high = 11.0,
      .low = 9.0,
      .close = 10.5,
      .bid_open = NAN,
      .bid_high = NAN,
      .bid_low = NAN,
      .bid_close = NAN,
      .ask_open = NAN,
      .ask_high = NAN,
      .ask_low = NAN,
      .ask_close = NAN,
      .volume = NAN,
      .volume_type = 0,
  };
  std::snprintf(candle.timestamp, sizeof(candle.timestamp),
                "2026-03-01 10:00:00.000000");
  candle.timestamp_micros = 1'772'374'800'000'000;

  NkbBacktestRuntimeConfig backtest_config{};
  backtest_config.from_timestamp_micros = candle.timestamp_micros;
  backtest_config.to_timestamp_micros = candle.timestamp_micros;
  backtest_config.active_until_minute = 1439;
  backtest_config.initial_capital = 10000.0;
  backtest_config.quantity_step = 1.0;
  backtest_config.minimum_quantity = 1.0;
  backtest_config.quantity_multiplier = 1.0;
  backtest_config.pnl_per_price_unit = 1.0;
  backtest_config.partial_fill_ratio = 1.0;
  backtest_config.pip_size = 0.0001;
  backtest_config.maximum_slippage = 10.0;
  backtest_config.trade_cost_methods[5] = 3;
  backtest_config.trade_cost_methods[6] = 3;

  NkbApiBacktestRunInput backtest_input{&candle, 1, &backtest_config, nullptr,
                                        0};
  NkbBacktestRuntimeDecision decisions[7]{};
  NkbBacktestRuntimeOrder orders[1]{};
  NkbBacktestRuntimeFill fills[2]{};
  NkbBacktestRuntimeResult backtest_result{};
  NkbApiBacktestRunOutput backtest_output{
      decisions, 7, orders, 1, fills, 2, nullptr, 0, &backtest_result};
  NkbApiRequest backtest_request{NKB_API_VERSION, NKB_API_MODULE_BACKTEST,
                                 NKB_API_OPERATION_RUN, &backtest_input,
                                 sizeof(backtest_input)};
  NkbApiResponse backtest_response{NKB_STATUS_OK, &backtest_output,
                                   sizeof(backtest_output), 0};

  assert(nikaido_execute(&backtest_request, &backtest_response) ==
         NKB_STATUS_OK);
  assert(backtest_response.output_size == sizeof(backtest_output));
  assert(backtest_result.processed_event_count == 7);
  assert(backtest_result.initial_capital == 10000.0);

  const double profit_loss[]{10.0, -5.0};
  const double capital_at_open[]{1000.0, 1010.0};
  NkbApiMonteCarloInput input{profit_loss,
                              capital_at_open,
                              2,
                              1,
                              2,
                              NKB_MONTE_CARLO_SHUFFLE,
                              NKB_MONTE_CARLO_FIXED_PL,
                              1000.0,
                              7};
  NkbMonteCarloResult results[1]{};
  NkbApiMonteCarloOutput output{results, 1};
  NkbApiRequest request{NKB_API_VERSION, NKB_API_MODULE_EVALUATION,
                        NKB_API_OPERATION_RUN, &input, sizeof(input)};
  NkbApiResponse response{NKB_STATUS_OK, &output, sizeof(output), 0};

  assert(nikaido_execute(&request, &response) == NKB_STATUS_OK);
  assert(response.status == NKB_STATUS_OK);
  assert(response.output_size == sizeof(output));
  assert(results[0].final_equity == 1005.0);

  request.version = NKB_API_VERSION + 1;
  assert(nikaido_execute(&request, &response) == NKB_STATUS_INVALID_ARGUMENT);

  request.version = NKB_API_VERSION;
  request.module = 999;
  assert(nikaido_execute(&request, &response) == NKB_STATUS_UNSUPPORTED_VALUE);

  NkbApiDatabaseBacktestRunInput database_input{};
  NkbApiDatabaseBacktestRunOutput database_output{};
  NkbApiRequest database_request{
      NKB_API_VERSION,
      NKB_API_MODULE_BACKTEST,
      NKB_API_OPERATION_RUN_DATABASE_BACKTEST,
      &database_input,
      sizeof(database_input),
  };
  NkbApiResponse database_response{
      NKB_STATUS_OK,
      &database_output,
      sizeof(database_output),
      0,
  };
  assert(nikaido_execute(&database_request, &database_response) ==
         NKB_STATUS_INVALID_ARGUMENT);

  assert(nikaido_execute(nullptr, &response) == NKB_STATUS_INVALID_ARGUMENT);
  return 0;
}
