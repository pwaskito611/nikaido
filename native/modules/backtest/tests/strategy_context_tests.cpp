#include "nikaido/api.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>

#ifndef NIKAIDO_CONTEXT_TEST_PLUGIN_PATH
#error NIKAIDO_CONTEXT_TEST_PLUGIN_PATH must be set by CMake
#endif

extern "C" void nkb_strategy_context_test_reset(void);
extern "C" std::uint32_t nkb_strategy_context_test_checks(void);

namespace {

NkbBacktestInputCandle candle(std::uint64_t id, const char *timestamp,
                              std::int64_t timestamp_micros) {
  NkbBacktestInputCandle result{};
  result.id = id;
  result.timestamp_micros = timestamp_micros;
  std::snprintf(result.timestamp, sizeof(result.timestamp), "%s", timestamp);
  result.candle.open = 1.0;
  result.candle.high = 1.01;
  result.candle.low = 0.99;
  result.candle.close = 1.0;
  result.candle.bid_open = NAN;
  result.candle.bid_high = NAN;
  result.candle.bid_low = NAN;
  result.candle.bid_close = NAN;
  result.candle.ask_open = NAN;
  result.candle.ask_high = NAN;
  result.candle.ask_low = NAN;
  result.candle.ask_close = NAN;
  result.candle.volume = 70.0;
  result.candle.volume_type = 1;
  return result;
}

} // namespace

int main() {
  assert(setenv("NIKAIDO_STRATEGY_LIBRARY",
                NIKAIDO_CONTEXT_TEST_PLUGIN_PATH, 1) == 0);
  nkb_strategy_context_test_reset();

  constexpr auto hour_micros = std::int64_t{3'600'000'000};
  constexpr auto jan_3_08 = std::int64_t{1'704'268'800'000'000};
  constexpr auto jan_3_10 = std::int64_t{1'704'276'000'000'000};
  constexpr auto jan_3_11 = std::int64_t{1'704'279'600'000'000};
  constexpr auto jan_3_12 = std::int64_t{1'704'283'200'000'000};

  NkbBacktestInputCandle candles[] = {
      candle(1, "2024-01-03 10:00:00.000000", jan_3_10),
      candle(2, "2024-01-03 11:00:00.000000", jan_3_11),
  };
  NkbBacktestInputCandle related_candles[] = {
      candle(7, "2024-01-03 08:00:00.000000", jan_3_08),
      candle(8, "2024-01-03 10:00:00.000000", jan_3_10),
      candle(9, "2024-01-03 11:00:00.000000", jan_3_11),
      candle(10, "2024-01-03 12:00:00.000000", jan_3_12),
  };
  const NkbStrategyRelatedPairSeries related_series{
      .market_pair_id = 2,
      .timeframe_type_id = 4,
      .base = "GBP",
      .quote = "USD",
      .candles = related_candles,
      .candle_count = 4,
  };
  const NkbStrategyFundamentalObservation fundamentals[] = {
      {.id = 50,
       .fundamental_id = 40,
       .market_pair_id = 1,
       .fundamental_name = "Macro",
       .category = "economic",
       .code = "CPI",
       .name = "Inflation",
       .value_json = "1.0",
       .datetime_timestamp_micros = jan_3_08,
       .released_at_timestamp_micros = jan_3_08,
       .visible_at_timestamp_micros = jan_3_08},
      {.id = 51,
       .fundamental_id = 40,
       .market_pair_id = 1,
       .fundamental_name = "Macro",
       .category = "economic",
       .code = "CPI",
       .name = "Inflation",
       .value_json = "2.0",
       .datetime_timestamp_micros = jan_3_10,
       .released_at_timestamp_micros = jan_3_11,
       .visible_at_timestamp_micros = jan_3_11},
      {.id = 52,
       .fundamental_id = 40,
       .market_pair_id = 1,
       .fundamental_name = "Macro",
       .category = "economic",
       .code = "GDP",
       .name = "Growth",
       .value_json = "3.0",
       .datetime_timestamp_micros = jan_3_12,
       .released_at_timestamp_micros = jan_3_10,
       .visible_at_timestamp_micros = jan_3_12},
  };
  const NkbStrategyNewsItem news[] = {
      {.id = 60,
       .market_pair_id = 1,
       .source = "wire",
       .title = "Available now",
       .content = "Known article",
       .published_at_timestamp_micros = jan_3_08,
       .available_at_timestamp_micros = jan_3_10,
       .impact_starts_at_timestamp_micros = jan_3_10 + hour_micros / 2,
       .impact_ends_at_timestamp_micros = jan_3_11,
       .relevance_score = 1.0,
       .impact_score = 0.5,
       .confidence_score = 0.8,
       .assessment_method = "manual"},
      {.id = 61,
       .market_pair_id = 1,
       .source = "wire",
       .title = "Future article",
       .content = "Not known yet",
       .published_at_timestamp_micros = jan_3_11,
       .available_at_timestamp_micros = jan_3_12,
       .impact_starts_at_timestamp_micros = jan_3_12,
       .impact_ends_at_timestamp_micros = jan_3_12 + hour_micros,
       .relevance_score = 1.0,
       .impact_score = -0.5,
       .confidence_score = 1.0,
       .assessment_method = "provider"},
  };
  const NkbStrategyCashFlow cash_flows[] = {
      {.id = 70,
       .market_pair_id = 1,
       .event_type = "dividend_adjustment",
       .status = "announced",
       .has_announced_at = 1,
       .has_ex_date = 1,
       .has_record_date = 0,
       .has_payable_at = 0,
       .announced_at_timestamp_micros = jan_3_08,
       .ex_date_timestamp_micros = jan_3_12,
       .record_date_timestamp_micros = 0,
       .payable_at_timestamp_micros = 0,
       .available_at_timestamp_micros = jan_3_08,
       .visible_at_timestamp_micros = jan_3_08,
       .amount_per_unit = 0.1,
       .source = "provider"},
      {.id = 71,
       .market_pair_id = 1,
       .event_type = "dividend_adjustment",
       .status = "announced",
       .has_announced_at = 1,
       .has_ex_date = 1,
       .has_record_date = 0,
       .has_payable_at = 0,
       .announced_at_timestamp_micros = jan_3_11,
       .ex_date_timestamp_micros = jan_3_12,
       .record_date_timestamp_micros = 0,
       .payable_at_timestamp_micros = 0,
       .available_at_timestamp_micros = jan_3_11,
       .visible_at_timestamp_micros = jan_3_11,
       .amount_per_unit = 0.2,
       .source = "provider"},
  };

  NkbBacktestRuntimeConfig config{};
  config.from_timestamp_micros = jan_3_10;
  config.to_timestamp_micros = jan_3_11;
  config.active_until_minute = 1439;
  config.initial_capital = 1000.0;
  config.quantity_step = 1.0;
  config.minimum_quantity = 1.0;
  config.quantity_multiplier = 1.0;
  config.pnl_per_price_unit = 1.0;
  config.partial_fill_ratio = 1.0;
  config.pip_size = 0.0001;
  config.maximum_slippage = 10.0;
    config.trade_cost_methods[5] = 3;
    config.trade_cost_methods[6] = 3;
  config.strategy_related_pairs = &related_series;
  config.strategy_related_pair_count = 1;
  config.strategy_fundamental_observations = fundamentals;
  config.strategy_fundamental_observation_count = 3;
  config.strategy_news_items = news;
  config.strategy_news_item_count = 2;
  config.strategy_cash_flows = cash_flows;
  config.strategy_cash_flow_count = 2;

  const auto event_capacity = 14U;
  NkbBacktestRuntimeDecision decisions[event_capacity]{};
  NkbBacktestRuntimeOrder orders[2]{};
  NkbBacktestRuntimeFill fills[4]{};
  NkbBacktestRuntimeResult result{};
  const NkbApiBacktestRunInput input{
      .candles = candles,
      .candle_count = 2,
      .config = &config,
      .cash_flows = nullptr,
      .cash_flow_count = 0,
  };
  const NkbApiBacktestRunOutput output{
      .decisions = decisions,
      .decision_capacity = event_capacity,
      .orders = orders,
      .order_capacity = 2,
      .fills = fills,
      .fill_capacity = 4,
      .cash_flow_events = nullptr,
      .cash_flow_event_capacity = 0,
      .result = &result,
  };
  const NkbApiRequest request{
      .version = NKB_API_VERSION,
      .module = NKB_API_MODULE_BACKTEST,
      .operation = NKB_API_OPERATION_RUN,
      .input = &input,
      .input_size = sizeof(input),
  };
  NkbApiResponse response{NKB_STATUS_OK, const_cast<NkbApiBacktestRunOutput *>(&output),
                          sizeof(output), 0};
    const auto status = nikaido_execute(&request, &response);
    if (status != NKB_STATUS_OK) {
        std::fprintf(stderr, "strategy context probe failed with status %d and flags %u\n",
                                 status, nkb_strategy_context_test_checks());
    }
    assert(status == NKB_STATUS_OK);
  assert(result.order_count == 1);
  assert((nkb_strategy_context_test_checks() & 0x7u) == 0x7u);
}