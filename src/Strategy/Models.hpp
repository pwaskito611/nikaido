#ifndef NIKAIDO_STRATEGY_MODELS_HPP
#define NIKAIDO_STRATEGY_MODELS_HPP

#include "Enums.hpp"
#include "nikaido_native.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace nikaido::strategy {

struct PreviousCandle {
  double low;
  double high;
  double bid_low;
  double ask_high;
};

struct StrategyMarketEvent {
  IntrabarPhase phase;
  std::string timestamp;
  double current_price;
  double current_bid;
  double current_ask;
  std::optional<PreviousCandle> previous_candle;
  std::span<const double> previous_closes;
};

using StrategyRelatedCandle = NkbBacktestInputCandle;
using StrategyRelatedPair = NkbStrategyRelatedPair;
using StrategyActiveOrder = NkbStrategyActiveOrder;
using StrategyFundamentalObservation = NkbStrategyFundamentalObservation;
using StrategyCashFlow = NkbStrategyCashFlow;
using StrategyNewsItem = NkbStrategyNewsItem;

struct StrategyExecutionContext {
  double current_capital;
  double pnl_per_price_unit;
  std::optional<StrategyActiveOrder> active_order;
  std::span<const NkbStrategyRelatedPair> related_pairs;
  std::span<const NkbStrategyFundamentalObservation> fundamental_observations;
  std::span<const NkbStrategyCashFlow> cash_flows;
  std::span<const NkbStrategyNewsItem> news_items;
};

struct StrategyState {
  std::optional<std::int64_t> completed_fast;
  std::optional<std::int64_t> completed_slow;
  std::vector<std::int64_t> completed_closes;
  bool history_initialized = false;
  StrategySignal pending_signal = StrategySignal::none;
  std::string open_candle_timestamp;
  std::string last_processed_close_timestamp;
};

struct StrategyDecision {
  StrategySignal signal = StrategySignal::none;
  std::optional<std::int64_t> stop_loss;
  std::optional<std::int64_t> take_profit;
  std::optional<std::int64_t> quantity;
};

struct StrategyExecutionResult {
  StrategyDecision decision;
  StrategyState state;
};

} // namespace nikaido::strategy

#endif
