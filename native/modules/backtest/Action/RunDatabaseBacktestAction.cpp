#include "RunDatabaseBacktestAction.hpp"

#include "modules/backtest/Process/BacktestResultSerializer.hpp"
#include "modules/backtest/Process/BacktestRuntime.hpp"
#include "modules/backtest/Repository/BacktestDataRepository.hpp"
#include "modules/backtest/Repository/BacktestResultRepository.hpp"
#include "ormpp/mysql.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <vector>

namespace nikaido::backtest {

std::int32_t run_database_action(const NkbApiRequest &request,
                                 NkbApiResponse &response) {
  if (request.input_size != sizeof(NkbApiDatabaseBacktestRunInput) ||
      response.output_capacity < sizeof(NkbApiDatabaseBacktestRunOutput)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto &input =
      *static_cast<const NkbApiDatabaseBacktestRunInput *>(request.input);
  auto &output =
      *static_cast<NkbApiDatabaseBacktestRunOutput *>(response.output);
  if (input.host == nullptr || input.username == nullptr ||
      input.password == nullptr || input.database == nullptr ||
      input.from == nullptr || input.to == nullptr ||
      input.market_pair_id == 0 || input.timeframe_type_id == 0 ||
      input.port == 0 || input.port > 65535) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  if ((input.pair_run_id == 0) != (input.execution_config_json == nullptr)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  repository::DatabaseConnection connection{
      .host = input.host,
      .username = input.username,
      .password = input.password,
      .database = input.database,
      .port = static_cast<int>(input.port),
  };
  ormpp::dbng<ormpp::mysql> database;
  repository::connect(database, connection);
  const repository::BacktestDataRepository repository(database);
  repository::MarketDataSnapshot snapshot{};
  try {
    snapshot = repository.load(input.market_pair_id, input.timeframe_type_id,
                               input.from, input.to,
                               input.config.cash_flows_enabled != 0);
  } catch (const repository::InvalidContractSpecification &) {
    return NKB_STATUS_INVALID_CONTRACT_SPECIFICATION;
  } catch (const repository::NoMarketData &) {
    return NKB_STATUS_NO_MARKET_DATA;
  }
  if (snapshot.candles.empty() ||
      snapshot.candles.size() > std::numeric_limits<std::uint64_t>::max() / 7) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  if (snapshot.timeframe_name.empty() ||
      snapshot.timeframe_name.size() >= sizeof(output.timeframe_name)) {
    return NKB_STATUS_INVALID_VALUE;
  }

  auto config = input.config;
  config.quantity_step = snapshot.quantity_step;
  config.minimum_quantity = snapshot.minimum_quantity;
  config.quantity_multiplier =
      snapshot.quantity_unit == "units" ? 1.0 : snapshot.contract_size;
  config.pnl_per_price_unit = snapshot.tick_value / snapshot.tick_size;
  config.initial_margin_rate = snapshot.initial_margin_rate;

  const auto candle_count = static_cast<std::uint64_t>(snapshot.candles.size());
  const auto decision_capacity = candle_count * 7;
  const auto fill_capacity = config.partial_fill_enabled != 0
                                 ? decision_capacity * 2
                                 : candle_count * 2;
  if (fill_capacity > std::numeric_limits<std::size_t>::max() /
                          sizeof(NkbBacktestRuntimeFill)) {
    return NKB_STATUS_OVERFLOW;
  }
  std::vector<NkbBacktestRuntimeDecision> decisions(decision_capacity);
  std::vector<NkbBacktestRuntimeOrder> orders(candle_count);
  std::vector<NkbBacktestRuntimeFill> fills(fill_capacity);
  std::vector<NkbBacktestRuntimeCashFlow> cash_flow_events(
      snapshot.cash_flows.size());
  NkbBacktestRuntimeResult result{};
  NkbStrategyState strategy_state{};
  const auto status = run_backtest(
      snapshot.candles.data(), candle_count, &config,
      snapshot.cash_flows.empty() ? nullptr : snapshot.cash_flows.data(),
      snapshot.cash_flows.size(), &strategy_state, decisions.data(),
      decisions.size(), orders.data(), orders.size(), fills.data(),
      fills.size(),
      cash_flow_events.empty() ? nullptr : cash_flow_events.data(),
      cash_flow_events.size(), &result);
  if (status != NKB_STATUS_OK) {
    return status;
  }

  if (input.pair_run_id != 0) {
    bool has_in_range_decision = false;
    const std::string_view start(input.from);
    const auto start_second =
        start.substr(0, std::min<std::size_t>(start.size(), 19));
    for (std::size_t index = 0; index < result.processed_event_count; ++index) {
      const auto candle_index = index / 7;
      const std::string_view candle_date(
          snapshot.candles[candle_index].timestamp);
      if (decisions[index].is_active == 1 &&
          candle_date.substr(0, 19) >= start_second) {
        has_in_range_decision = true;
        break;
      }
    }
    if (!has_in_range_decision) {
      return NKB_STATUS_NO_MARKET_DATA;
    }
    const auto persisted_result = process::serialize_persisted_result(
        snapshot, input.timeframe_type_id, input.from, input.to,
        input.execution_config_json, config, result,
        std::span(decisions.data(), result.processed_event_count),
        std::span(orders.data(), result.order_count),
        std::span(fills.data(), result.fill_count),
        std::span(cash_flow_events.data(), result.cash_flow_count));
    repository::BacktestResultRepository(database).record_success(
        input.pair_run_id, persisted_result);

    output = {};
    output.result = result;
    output.contract_size = snapshot.contract_size;
    output.tick_size = snapshot.tick_size;
    output.tick_value = snapshot.tick_value;
    output.minimum_quantity = snapshot.minimum_quantity;
    output.quantity_step = snapshot.quantity_step;
    output.initial_margin_rate = snapshot.initial_margin_rate;
    output.quantity_unit = snapshot.quantity_unit == "units"      ? 0
                           : snapshot.quantity_unit == "contract" ? 1
                                                                  : 2;
    std::memcpy(output.timeframe_name, snapshot.timeframe_name.c_str(),
                snapshot.timeframe_name.size() + 1);
    response.output_size = sizeof(output);
    return NKB_STATUS_OK;
  }

  const auto copy = [](const auto &source, std::uint64_t count) {
    using Value = typename std::decay_t<decltype(source)>::value_type;
    if (count == 0) {
      return static_cast<Value *>(nullptr);
    }
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(Value)) {
      throw std::overflow_error("Native backtest result allocation overflow.");
    }
    auto *memory = static_cast<Value *>(std::malloc(sizeof(Value) * count));
    if (memory == nullptr) {
      throw std::bad_alloc();
    }
    std::memcpy(memory, source.data(), sizeof(Value) * count);
    return memory;
  };

  std::unique_ptr<NkbBacktestInputCandle, decltype(&std::free)> output_candles(
      copy(snapshot.candles, candle_count), &std::free);
  std::unique_ptr<NkbBacktestRuntimeDecision, decltype(&std::free)>
      output_decisions(copy(decisions, result.processed_event_count),
                       &std::free);
  std::unique_ptr<NkbBacktestRuntimeOrder, decltype(&std::free)> output_orders(
      copy(orders, result.order_count), &std::free);
  std::unique_ptr<NkbBacktestRuntimeFill, decltype(&std::free)> output_fills(
      copy(fills, result.fill_count), &std::free);
  std::unique_ptr<NkbBacktestRuntimeCashFlow, decltype(&std::free)>
      output_cash_flows(copy(cash_flow_events, result.cash_flow_count),
                        &std::free);

  output = {};
  output.candles = output_candles.release();
  output.candle_count = candle_count;
  output.decisions = output_decisions.release();
  output.decision_count = result.processed_event_count;
  output.orders = output_orders.release();
  output.order_count = result.order_count;
  output.fills = output_fills.release();
  output.fill_count = result.fill_count;
  output.cash_flow_events = output_cash_flows.release();
  output.cash_flow_event_count = result.cash_flow_count;
  output.result = result;
  output.contract_size = snapshot.contract_size;
  output.tick_size = snapshot.tick_size;
  output.tick_value = snapshot.tick_value;
  output.minimum_quantity = snapshot.minimum_quantity;
  output.quantity_step = snapshot.quantity_step;
  output.initial_margin_rate = snapshot.initial_margin_rate;
  output.quantity_unit = snapshot.quantity_unit == "units"      ? 0
                         : snapshot.quantity_unit == "contract" ? 1
                                                                : 2;
  std::memcpy(output.timeframe_name, snapshot.timeframe_name.c_str(),
              snapshot.timeframe_name.size() + 1);
  response.output_size = sizeof(output);
  return NKB_STATUS_OK;
}

} // namespace nikaido::backtest
