#include "modules/backtest/Process/BacktestResultSerializer.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

int main() {
  nikaido::backtest::repository::MarketDataSnapshot snapshot{};
  snapshot.market_pair_id = 7;
  snapshot.base = "EUR";
  snapshot.quote = "USD";
  snapshot.timeframe_name = "1h";
  snapshot.quantity_unit = "units";
  snapshot.contract_size = 1.0;
  NkbBacktestInputCandle candle{};
  candle.id = 31;
  candle.candle.open = 1.10;
  candle.candle.high = 1.12;
  candle.candle.low = 1.09;
  candle.candle.close = 1.11;
  candle.candle.bid_open = 1.0998;
  candle.candle.ask_open = 1.1002;
  candle.candle.volume = 100.0;
  candle.candle.volume_type = 1;
  std::snprintf(candle.timestamp, sizeof(candle.timestamp),
                "2026-10-10 10:00:00.000000");
  snapshot.candles.push_back(candle);

  NkbBacktestRuntimeConfig config{};
  config.initial_capital = 1000.0;
  NkbBacktestRuntimeResult result{};
  result.initial_capital = 1000.0;
  result.ending_capital = 1010.0;

  NkbBacktestRuntimeDecision decision{};
  std::snprintf(decision.timestamp, sizeof(decision.timestamp),
                "2026-10-10 10:00:00.000000");
  decision.phase = 0;
  decision.is_active = 1;
  decision.signal = 1;
  decision.has_quantity = 1;
  decision.quantity = 2.0;
  decision.entry_status = 1;
  decision.mid = 1.10;
  decision.source_high = 1.12;
  decision.source_low = 1.09;
  decision.bid = 1.0998;
  decision.ask = 1.1002;
  decision.volume = 100.0;
  decision.volume_type = 1;

  const std::string execution_config = R"({"include_cash_flows":false})";
  const auto json = nikaido::backtest::process::serialize_persisted_result(
      snapshot, 4, "2026-10-10 00:00:00.000000",
      "2026-10-11 00:00:00.000000", execution_config, config, result,
      std::span(&decision, 1), std::span<const NkbBacktestRuntimeOrder>{},
      std::span<const NkbBacktestRuntimeFill>{},
      std::span<const NkbBacktestRuntimeCashFlow>{});

  assert(json.find("\"pair\":\"EUR/USD\"") != std::string::npos);
  assert(json.find("\"timeframe\":\"1h\"") != std::string::npos);
  assert(json.find("\"quantity_unit\":\"units\"") != std::string::npos);
  assert(json.find("\"signal\":\"long\"") != std::string::npos);
  assert(json.find("\"entry_order_status\":\"filled\"") != std::string::npos);
  assert(json.find("\"intrabar_phase\":\"open\"") != std::string::npos);
  assert(json.find("\"execution_config\":{" ) != std::string::npos);
  assert(json.find("\"ending_capital\":1010") != std::string::npos);
}