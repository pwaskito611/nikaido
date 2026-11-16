#include "nikaido/api.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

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

  NkbApiEvaluationLoadInput evaluation_input{};
  NkbApiEvaluationLoadOutput evaluation_output{};
  NkbApiRequest evaluation_request{
      NKB_API_VERSION,
      NKB_API_MODULE_EVALUATION,
      NKB_API_OPERATION_LOAD_EVALUATION_RESULTS,
      &evaluation_input,
      sizeof(evaluation_input),
  };
  NkbApiResponse evaluation_response{
      NKB_STATUS_OK,
      &evaluation_output,
      sizeof(evaluation_output),
      0,
  };
  assert(nikaido_execute(&evaluation_request, &evaluation_response) ==
         NKB_STATUS_INVALID_ARGUMENT);

  NkbApiPersistedMonteCarloInput persisted_monte_carlo_input{};
  NkbApiPersistedMonteCarloOutput persisted_monte_carlo_output{};
  NkbApiRequest persisted_monte_carlo_request{
      NKB_API_VERSION,
      NKB_API_MODULE_EVALUATION,
      NKB_API_OPERATION_RUN_PERSISTED_MONTE_CARLO,
      &persisted_monte_carlo_input,
      sizeof(persisted_monte_carlo_input),
  };
  NkbApiResponse persisted_monte_carlo_response{
      NKB_STATUS_OK,
      &persisted_monte_carlo_output,
      sizeof(persisted_monte_carlo_output),
      0,
  };
  assert(nikaido_execute(&persisted_monte_carlo_request,
                         &persisted_monte_carlo_response) ==
         NKB_STATUS_INVALID_ARGUMENT);

  NkbApiPersistedOverallMonteCarloInput persisted_overall_monte_carlo_input{};
  NkbApiPersistedMonteCarloOutput persisted_overall_monte_carlo_output{};
  NkbApiRequest persisted_overall_monte_carlo_request{
      NKB_API_VERSION,
      NKB_API_MODULE_EVALUATION,
      NKB_API_OPERATION_RUN_PERSISTED_OVERALL_MONTE_CARLO,
      &persisted_overall_monte_carlo_input,
      sizeof(persisted_overall_monte_carlo_input),
  };
  NkbApiResponse persisted_overall_monte_carlo_response{
      NKB_STATUS_OK,
      &persisted_overall_monte_carlo_output,
      sizeof(persisted_overall_monte_carlo_output),
      0,
  };
  assert(nikaido_execute(&persisted_overall_monte_carlo_request,
                         &persisted_overall_monte_carlo_response) ==
         NKB_STATUS_INVALID_ARGUMENT);

  constexpr auto session_result =
      R"({"initial_capital":100,"ending_capital":100,"pair":"EUR/USD","results":[],"order_history":[]})";
  char session_page_json[4096]{};
  NkbApiSessionEvaluationPageInput session_page_input{
      .result_json = session_result,
      .page = 1,
      .page_size = 10,
      .cluster_count = 0,
      .selected_cluster = 1,
  };
  NkbApiSessionEvaluationPageOutput session_page_output{
      .json = session_page_json,
      .json_capacity = sizeof(session_page_json),
  };
  NkbApiRequest session_page_request{
      NKB_API_VERSION,
      NKB_API_MODULE_EVALUATION,
      NKB_API_OPERATION_BUILD_SESSION_EVALUATION_PAGE,
      &session_page_input,
      sizeof(session_page_input),
  };
  NkbApiResponse session_page_response{
      NKB_STATUS_OK,
      &session_page_output,
      sizeof(session_page_output),
      0,
  };
  assert(nikaido_execute(&session_page_request, &session_page_response) ==
         NKB_STATUS_OK);
  assert(session_page_response.output_size > 0);
  assert(std::strstr(session_page_json, "\"order_count\":0") != nullptr);

  NkbApiSessionStressMetricsInput session_stress_input{
      .result_json = session_result,
      .stress_parameter = 0.0,
  };
  NkbApiSessionStressMetricsOutput session_stress_output{};
  NkbApiRequest session_stress_request{
      NKB_API_VERSION,
      NKB_API_MODULE_EVALUATION,
      NKB_API_OPERATION_CALCULATE_SESSION_STRESS_METRICS,
      &session_stress_input,
      sizeof(session_stress_input),
  };
  NkbApiResponse session_stress_response{
      NKB_STATUS_OK,
      &session_stress_output,
      sizeof(session_stress_output),
      0,
  };
  assert(nikaido_execute(&session_stress_request, &session_stress_response) ==
         NKB_STATUS_OK);
  assert(session_stress_output.baseline.values[0] == 0.0);
  assert(session_stress_output.scenario.values[0] == 0.0);

  char session_spread_json[4096]{};
  NkbApiSessionSpreadStressInput session_spread_input{
      .result_json = session_result,
      .addition_pips = 1.0,
      .synthetic_spread = 1,
      .output_capacity_limit = sizeof(session_spread_json),
  };
  NkbApiSessionSpreadStressOutput session_spread_output{
      .json = session_spread_json,
      .json_capacity = sizeof(session_spread_json),
  };
  NkbApiRequest session_spread_request{
      NKB_API_VERSION,
      NKB_API_MODULE_EVALUATION,
      NKB_API_OPERATION_CALCULATE_SESSION_SPREAD_STRESS,
      &session_spread_input,
      sizeof(session_spread_input),
  };
  NkbApiResponse session_spread_response{
      NKB_STATUS_OK,
      &session_spread_output,
      sizeof(session_spread_output),
      0,
  };
  assert(nikaido_execute(&session_spread_request, &session_spread_response) ==
         NKB_STATUS_OK);
  assert(session_spread_response.output_size > 0);
  assert(std::strstr(session_spread_json, "\"synthetic\":true") != nullptr);

  NkbApiPersistedStressMetricsInput stress_metrics_input{};
  NkbApiPersistedStressMetricsOutput stress_metrics_output{};
  NkbApiRequest stress_metrics_request{
      NKB_API_VERSION,
      NKB_API_MODULE_EVALUATION,
      NKB_API_OPERATION_CALCULATE_PERSISTED_STRESS_METRICS,
      &stress_metrics_input,
      sizeof(stress_metrics_input),
  };
  NkbApiResponse stress_metrics_response{
      NKB_STATUS_OK,
      &stress_metrics_output,
      sizeof(stress_metrics_output),
      0,
  };
  assert(nikaido_execute(&stress_metrics_request, &stress_metrics_response) ==
         NKB_STATUS_INVALID_ARGUMENT);

  NkbApiPersistedOverallEvaluationInput overall_input{};
  NkbApiPersistedOverallEvaluationOutput overall_output{};
  NkbApiRequest overall_request{
      NKB_API_VERSION,
      NKB_API_MODULE_EVALUATION,
      NKB_API_OPERATION_COMBINE_PERSISTED_OVERALL_EVALUATION,
      &overall_input,
      sizeof(overall_input),
  };
  NkbApiResponse overall_response{
      NKB_STATUS_OK,
      &overall_output,
      sizeof(overall_output),
      0,
  };
  assert(nikaido_execute(&overall_request, &overall_response) ==
         NKB_STATUS_INVALID_ARGUMENT);

  NkbApiPersistedEvaluationPageInput page_input{};
  NkbApiPersistedEvaluationPageOutput page_output{};
  NkbApiRequest page_request{
      NKB_API_VERSION,
      NKB_API_MODULE_EVALUATION,
      NKB_API_OPERATION_LOAD_PERSISTED_EVALUATION_PAGE,
      &page_input,
      sizeof(page_input),
  };
  NkbApiResponse page_response{
      NKB_STATUS_OK,
      &page_output,
      sizeof(page_output),
      0,
  };
  assert(nikaido_execute(&page_request, &page_response) ==
         NKB_STATUS_INVALID_ARGUMENT);

  NkbApiPersistedSpreadStressInput spread_stress_input{};
  NkbApiPersistedSpreadStressOutput spread_stress_output{};
  NkbApiRequest spread_stress_request{
      NKB_API_VERSION,
      NKB_API_MODULE_EVALUATION,
      NKB_API_OPERATION_CALCULATE_PERSISTED_SPREAD_STRESS,
      &spread_stress_input,
      sizeof(spread_stress_input),
  };
  NkbApiResponse spread_stress_response{
      NKB_STATUS_OK,
      &spread_stress_output,
      sizeof(spread_stress_output),
      0,
  };
  assert(nikaido_execute(&spread_stress_request, &spread_stress_response) ==
         NKB_STATUS_INVALID_ARGUMENT);

  const NkbEvaluationMetricsInput metrics_input{
      .trades = nullptr,
      .trade_count = 0,
      .movements = nullptr,
      .movement_count = 0,
      .initial_capital = 1000.0,
  };
  NkbEvaluationMetricsOutput metrics_output{};
  const NkbApiRequest metrics_request{
      NKB_API_VERSION,
      NKB_API_MODULE_EVALUATION,
      NKB_API_OPERATION_CALCULATE_EVALUATION_METRICS,
      &metrics_input,
      sizeof(metrics_input),
  };
  NkbApiResponse metrics_response{
      NKB_STATUS_OK,
      &metrics_output,
      sizeof(metrics_output),
      0,
  };
  assert(nikaido_execute(&metrics_request, &metrics_response) == NKB_STATUS_OK);
  assert(metrics_response.output_size == sizeof(metrics_output));
  assert(metrics_output.has_profit_factor == 0);

  const NkbApiEvaluationLoadInput persisted_input{};
  NkbEvaluationMetricsOutput persisted_output{};
  const NkbApiRequest persisted_request{
      NKB_API_VERSION,
      NKB_API_MODULE_EVALUATION,
      NKB_API_OPERATION_CALCULATE_PERSISTED_PAIR_METRICS,
      &persisted_input,
      sizeof(persisted_input),
  };
  NkbApiResponse persisted_response{
      NKB_STATUS_OK,
      &persisted_output,
      sizeof(persisted_output),
      0,
  };
  assert(nikaido_execute(&persisted_request, &persisted_response) ==
         NKB_STATUS_INVALID_ARGUMENT);

  assert(nikaido_execute(nullptr, &response) == NKB_STATUS_INVALID_ARGUMENT);
  return 0;
}
