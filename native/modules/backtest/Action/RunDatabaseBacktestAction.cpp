// native/modules/backtest/action/RunDatabaseBacktestAction.cpp
#include "RunDatabaseBacktestAction.hpp"

#include "modules/backtest/Process/BacktestResultSerializer.hpp"
#include "modules/backtest/Process/BacktestRuntime.hpp"
#include "modules/backtest/Repository/BacktestDataRepository.hpp"
#include "modules/backtest/Repository/BacktestResultRepository.hpp"
#include "ormpp/mysql.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <array>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nikaido::backtest {
namespace {

// Step 1: Compile-time capacity constants used to size runtime buffers.
constexpr std::uint64_t kDecisionCapacityPerCandle = 7;
constexpr std::uint64_t kFillCapacityMultiplier = 2;
constexpr std::size_t kTimestampPrefixLength = 19;

using Database = ormpp::dbng<ormpp::mysql>;

struct ParsedBacktestCall {
  ParsedRequest parsed{};
  NkbApiDatabaseBacktestRunOutput output{};
  NkbApiRequest  request{};
  NkbApiResponse response{};
};

struct StrategyContext {
  std::vector<NkbStrategyRelatedPairSeries> related_pairs;
  std::vector<NkbStrategyFundamentalObservation> fundamentals;
  std::vector<NkbStrategyNewsItem> news;
  std::vector<NkbStrategyCashFlow> cash_flows;
};

struct RuntimeBuffers {
  std::vector<NkbBacktestRuntimeDecision> decisions;
  std::vector<NkbBacktestRuntimeOrder> orders;
  std::vector<NkbBacktestRuntimeFill> fills;
  std::vector<NkbBacktestRuntimeCashFlow> cash_flow_events;
};

struct InlineOutput {
  std::unique_ptr<NkbBacktestInputCandle, decltype(&std::free)> candles{
      nullptr, &std::free};
  std::unique_ptr<NkbBacktestRuntimeDecision, decltype(&std::free)> decisions{
      nullptr, &std::free};
  std::unique_ptr<NkbBacktestRuntimeOrder, decltype(&std::free)> orders{
      nullptr, &std::free};
  std::unique_ptr<NkbBacktestRuntimeFill, decltype(&std::free)> fills{
      nullptr, &std::free};
  std::unique_ptr<NkbBacktestRuntimeCashFlow, decltype(&std::free)>
      cash_flow_events{nullptr, &std::free};
};

// === Validation ============================================================

std::int32_t validate_request_shapes(const NkbApiRequest &request,
                                     const NkbApiResponse &response) {
  // Step 1: Ensure the request input struct size matches the expected ABI size.
  if (request.input_size != sizeof(NkbApiDatabaseBacktestRunInput) ||
      response.output_capacity < sizeof(NkbApiDatabaseBacktestRunOutput)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  // Step 2: Shapes are valid.
  return NKB_STATUS_OK;
}

std::int32_t validate_input(const NkbApiDatabaseBacktestRunInput &input) {
  // Step 1: Reject null pointers and out-of-range numeric identifiers.
  if (input.host == nullptr || input.username == nullptr ||
      input.password == nullptr || input.database == nullptr ||
      input.from == nullptr || input.to == nullptr ||
      input.market_pair_id == 0 || input.timeframe_type_id == 0 ||
      input.port == 0 || input.port > 65535) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  // Step 2: Ensure pair_run_id and execution_config_json are consistent.
  if ((input.pair_run_id == 0) != (input.execution_config_json == nullptr)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  // Step 3: Input is valid.
  return NKB_STATUS_OK;
}

std::int32_t validate_snapshot(const repository::MarketDataSnapshot &snapshot,
                               const NkbApiDatabaseBacktestRunOutput &output) {
  // Step 1: Ensure candles exist and decision capacity math will not overflow.
  if (snapshot.candles.empty() ||
      snapshot.candles.size() >
          std::numeric_limits<std::uint64_t>::max() /
              kDecisionCapacityPerCandle) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  // Step 2: Ensure the timeframe name fits into the fixed-size output buffer.
  if (snapshot.timeframe_name.empty() ||
      snapshot.timeframe_name.size() >= sizeof(output.timeframe_name)) {
    return NKB_STATUS_INVALID_VALUE;
  }
  // Step 3: Snapshot is valid.
  return NKB_STATUS_OK;
}

// === Database access =======================================================

repository::DatabaseConnection make_connection(
    const NkbApiDatabaseBacktestRunInput &input) {
  // Step 1: Copy connection settings from the ABI input into the repository type.
  return repository::DatabaseConnection{
      .host = input.host,
      .username = input.username,
      .password = input.password,
      .database = input.database,
      .port = static_cast<int>(input.port),
  };
}

std::expected<repository::MarketDataSnapshot, std::int32_t> load_snapshot(
    Database &database, const NkbApiDatabaseBacktestRunInput &input) {
  // Step 1: Construct the data repository around the database handle.
  const repository::BacktestDataRepository data_repository(database);
  try {
    // Step 2: Load the market data snapshot for the requested range.
    return data_repository.load(
        input.market_pair_id, input.timeframe_type_id, input.from, input.to,
        input.config.market_context_enabled != 0);
  } catch (const repository::InvalidContractSpecification &) {
    // Step 3a: Map contract errors to the ABI status.
    return std::unexpected(NKB_STATUS_INVALID_CONTRACT_SPECIFICATION);
  } catch (const repository::NoMarketData &) {
    // Step 3b: Map missing-data errors to the ABI status.
    return std::unexpected(NKB_STATUS_NO_MARKET_DATA);
  }
}

// === Config enrichment =====================================================

NkbBacktestRuntimeConfig enrich_config(
    const NkbBacktestRuntimeConfig &base,
    const repository::MarketDataSnapshot &snapshot) {
  // Step 1: Start from the caller-provided base configuration.
  auto config = base;
  // Step 2: Override quantity-related fields from the loaded contract metadata.
  config.quantity_step = snapshot.quantity_step;
  config.minimum_quantity = snapshot.minimum_quantity;
  // Step 3: Derive quantity multiplier from the quantity unit type.
  config.quantity_multiplier =
      snapshot.quantity_unit == "units" ? 1.0 : snapshot.contract_size;
  // Step 4: Derive PnL per price unit from tick value and tick size.
  config.pnl_per_price_unit = snapshot.tick_value / snapshot.tick_size;
  // Step 5: Copy the initial margin rate.
  config.initial_margin_rate = snapshot.initial_margin_rate;
  // Step 6: Return the enriched configuration.
  return config;
}

// === Strategy context (gated by market_context_enabled) ====================

StrategyContext build_strategy_context(
    const repository::MarketDataSnapshot &snapshot,
    bool market_context_enabled) {
  // Step 1: Prepare an empty context (returned early if context is disabled).
  StrategyContext context;
  if (!market_context_enabled) {
    return context;
  }

  // Step 2: Flatten related-pair candles into the ABI view.
  context.related_pairs.reserve(snapshot.related_pairs.size());
  for (const auto &pair : snapshot.related_pairs) {
    context.related_pairs.push_back({
        pair.market_pair_id,
        pair.timeframe_type_id,
        pair.base.c_str(),
        pair.quote.c_str(),
        pair.candles.data(),
        pair.candles.size(),
    });
  }

  // Step 3: Flatten fundamental observations into the ABI view.
  context.fundamentals.reserve(snapshot.fundamental_observations.size());
  for (const auto &observation : snapshot.fundamental_observations) {
    context.fundamentals.push_back({
        observation.id,
        observation.fundamental_id,
        observation.market_pair_id,
        observation.fundamental_name.c_str(),
        observation.category.c_str(),
        observation.code.c_str(),
        observation.name.c_str(),
        observation.value_json.c_str(),
        observation.datetime_timestamp_micros,
        observation.released_at_timestamp_micros,
        observation.visible_at_timestamp_micros,
    });
  }

  // Step 4: Flatten news items into the ABI view.
  context.news.reserve(snapshot.news_items.size());
  for (const auto &item : snapshot.news_items) {
    context.news.push_back({
        item.id,
        item.market_pair_id,
        item.source.c_str(),
        item.title.c_str(),
        item.content.c_str(),
        item.published_at_timestamp_micros,
        item.available_at_timestamp_micros,
        item.impact_starts_at_timestamp_micros,
        item.impact_ends_at_timestamp_micros,
        item.relevance_score,
        item.impact_score,
        item.confidence_score,
        item.assessment_method.c_str(),
    });
  }

  // Step 5: Flatten strategy cash flows into the ABI view.
  context.cash_flows.reserve(snapshot.strategy_cash_flows.size());
  for (const auto &flow : snapshot.strategy_cash_flows) {
    context.cash_flows.push_back({
        flow.id,
        flow.market_pair_id,
        flow.event_type.c_str(),
        flow.status.c_str(),
        flow.announced_at_timestamp_micros.has_value(),
        flow.ex_date_timestamp_micros.has_value(),
        flow.record_date_timestamp_micros.has_value(),
        flow.payable_at_timestamp_micros.has_value(),
        flow.announced_at_timestamp_micros.value_or(0),
        flow.ex_date_timestamp_micros.value_or(0),
        flow.record_date_timestamp_micros.value_or(0),
        flow.payable_at_timestamp_micros.value_or(0),
        flow.available_at_timestamp_micros,
        flow.visible_at_timestamp_micros,
        flow.amount_per_unit,
        flow.source.c_str(),
    });
  }

  // Step 6: Return the populated strategy context.
  return context;
}

void attach_strategy_context(NkbBacktestRuntimeConfig &config,
                             StrategyContext &context) {
  // Step 1: Attach related-pair span to the runtime config.
  config.strategy_related_pairs =
      context.related_pairs.empty() ? nullptr : context.related_pairs.data();
  config.strategy_related_pair_count = context.related_pairs.size();
  // Step 2: Attach fundamental observation span to the runtime config.
  config.strategy_fundamental_observations =
      context.fundamentals.empty() ? nullptr : context.fundamentals.data();
  config.strategy_fundamental_observation_count = context.fundamentals.size();
  // Step 3: Attach news item span to the runtime config.
  config.strategy_news_items =
      context.news.empty() ? nullptr : context.news.data();
  config.strategy_news_item_count = context.news.size();
  // Step 4: Attach cash-flow span to the runtime config.
  config.strategy_cash_flows =
      context.cash_flows.empty() ? nullptr : context.cash_flows.data();
  config.strategy_cash_flow_count = context.cash_flows.size();
}

// === Buffer allocation =====================================================

std::int32_t allocate_runtime_buffers(std::uint64_t candle_count,
                                      const NkbBacktestRuntimeConfig &config,
                                      RuntimeBuffers &buffers) {
  // Step 1: Compute the decision buffer capacity from candle count.
  const auto decision_capacity = candle_count * kDecisionCapacityPerCandle;
  // Step 2: Choose the fill base size depending on partial-fill mode.
  const auto fill_base = config.partial_fill_enabled != 0 ? decision_capacity
                                                          : candle_count;
  // Step 3: Apply the fill capacity multiplier.
  const auto fill_capacity = fill_base * kFillCapacityMultiplier;
  // Step 4: Guard against size_t overflow when sizing the fill buffer.
  if (fill_capacity > std::numeric_limits<std::size_t>::max() /
                          sizeof(NkbBacktestRuntimeFill)) {
    return NKB_STATUS_OVERFLOW;
  }
  // Step 5: Resize the buffers to their target capacities.
  buffers.decisions.resize(decision_capacity);
  buffers.orders.resize(candle_count);
  buffers.fills.resize(fill_capacity);
  // Step 6: Allocation succeeded.
  return NKB_STATUS_OK;
}

// === Backtest execution ====================================================

std::int32_t run_with_buffers(const repository::MarketDataSnapshot &snapshot,
                              NkbBacktestRuntimeConfig &config,
                              RuntimeBuffers &buffers,
                              NkbBacktestRuntimeResult &result) {
  // Step 1: Convert the candle count into the ABI expected type.
  const auto candle_count =
      static_cast<std::uint64_t>(snapshot.candles.size());
  // Step 2: Create a fresh strategy state for the runtime.
  NkbStrategyState strategy_state{};
  // Step 3: Invoke the runtime backtest with the prepared buffers.
  return run_backtest(
      snapshot.candles.data(), candle_count, &config,
      snapshot.cash_flows.empty() ? nullptr : snapshot.cash_flows.data(),
      snapshot.cash_flows.size(), &strategy_state, buffers.decisions.data(),
      buffers.decisions.size(), buffers.orders.data(), buffers.orders.size(),
      buffers.fills.data(), buffers.fills.size(),
      buffers.cash_flow_events.empty() ? nullptr
                                       : buffers.cash_flow_events.data(),
      buffers.cash_flow_events.size(), &result);
}

// === Persistence (pair_run_id != 0) ========================================

bool has_in_range_active_decision(
    const repository::MarketDataSnapshot &snapshot,
    std::span<const NkbBacktestRuntimeDecision> decisions,
    std::string_view start_second) {
  // Step 1: Iterate every decision produced by the runtime.
  for (std::size_t index = 0; index < decisions.size(); ++index) {
    // Step 2: Map the decision index back to its owning candle.
    const auto candle_index = index / kDecisionCapacityPerCandle;
    const std::string_view candle_date(
        snapshot.candles[candle_index].timestamp);
    // Step 3: Report the first active decision at/after the requested start.
    if (decisions[index].is_active == 1 &&
        candle_date.substr(0, kTimestampPrefixLength) >= start_second) {
      return true;
    }
  }
  // Step 4: No qualifying active decision was found.
  return false;
}

std::int32_t persist_result(
    Database &database, const NkbApiDatabaseBacktestRunInput &input,
    const repository::MarketDataSnapshot &snapshot,
    const NkbBacktestRuntimeConfig &config,
    const NkbBacktestRuntimeResult &result, const RuntimeBuffers &buffers) {
  // Step 1: Derive the truncated start timestamp for range filtering.
  const std::string_view start(input.from);
  const auto start_second =
      start.substr(0, std::min(start.size(), kTimestampPrefixLength));
  // Step 2: View the produced decisions as a span for the check below.
  const std::span<const NkbBacktestRuntimeDecision> decisions(
      buffers.decisions.data(), result.processed_event_count);
  // Step 3: Bail out if there is no active decision within the requested range.
  if (!has_in_range_active_decision(snapshot, decisions, start_second)) {
    return NKB_STATUS_NO_MARKET_DATA;
  }

  // Step 4: Serialize the runtime result into a persistable form.
  const auto persisted_result = process::serialize_persisted_result(
      snapshot, input.timeframe_type_id, input.from, input.to,
      input.execution_config_json, config, result,
      std::span(buffers.decisions.data(), result.processed_event_count),
      std::span(buffers.orders.data(), result.order_count),
      std::span(buffers.fills.data(), result.fill_count),
      std::span(buffers.cash_flow_events.data(), result.cash_flow_count));
  // Step 5: Persist the serialized result against the pair_run_id.
  repository::BacktestResultRepository(database).record_success(
      input.pair_run_id, persisted_result);
  // Step 6: Persistence completed successfully.
  return NKB_STATUS_OK;
}

// === Inline export (pair_run_id == 0) ======================================

template <typename Value>
std::unique_ptr<Value, decltype(&std::free)> copy_buffer(const Value *source,
                                                         std::uint64_t count) {
  // Step 1: Empty buffers map to a null owner.
  if (count == 0) {
    return {nullptr, &std::free};
  }
  // Step 2: Guard against size_t overflow when sizing the allocation.
  if (count > std::numeric_limits<std::size_t>::max() / sizeof(Value)) {
    throw std::overflow_error("Native backtest result allocation overflow.");
  }
  // Step 3: Allocate memory for the copy.
  auto *memory = static_cast<Value *>(std::malloc(sizeof(Value) * count));
  if (memory == nullptr) {
    throw std::bad_alloc();
  }
  // Step 4: Copy the values into the owned allocation.
  std::memcpy(memory, source, sizeof(Value) * count);
  // Step 5: Wrap the allocation in a free()-owning unique_ptr.
  return {memory, &std::free};
}

InlineOutput build_inline_output(const repository::MarketDataSnapshot &snapshot,
                                 const RuntimeBuffers &buffers,
                                 const NkbBacktestRuntimeResult &result) {
  // Step 1: Prepare the inline output holder.
  InlineOutput inline_output;
  // Step 2: Copy candles into an owned allocation.
  inline_output.candles =
      copy_buffer(snapshot.candles.data(), snapshot.candles.size());
  // Step 3: Copy decisions into an owned allocation.
  inline_output.decisions =
      copy_buffer(buffers.decisions.data(), result.processed_event_count);
  // Step 4: Copy orders into an owned allocation.
  inline_output.orders = copy_buffer(buffers.orders.data(), result.order_count);
  // Step 5: Copy fills into an owned allocation.
  inline_output.fills = copy_buffer(buffers.fills.data(), result.fill_count);
  // Step 6: Copy cash-flow events into an owned allocation.
  inline_output.cash_flow_events =
      copy_buffer(buffers.cash_flow_events.data(), result.cash_flow_count);
  // Step 7: Return the assembled inline output.
  return inline_output;
}

void fill_result_and_metadata(NkbApiDatabaseBacktestRunOutput &output,
                              const NkbBacktestRuntimeResult &result,
                              const repository::MarketDataSnapshot &snapshot) {
  // Step 1: Copy the runtime result summary into the ABI output.
  output.result = result;
  // Step 2: Copy contract specification fields from the snapshot.
  output.contract_size = snapshot.contract_size;
  output.tick_size = snapshot.tick_size;
  output.tick_value = snapshot.tick_value;
  output.minimum_quantity = snapshot.minimum_quantity;
  output.quantity_step = snapshot.quantity_step;
  output.initial_margin_rate = snapshot.initial_margin_rate;
  // Step 3: Map quantity_unit string to the ABI enum value.
  output.quantity_unit = snapshot.quantity_unit == "units"      ? 0
                         : snapshot.quantity_unit == "contract" ? 1
                                                                : 2;
  // Step 4: Copy the timeframe name into the fixed-size output buffer.
  std::memcpy(output.timeframe_name, snapshot.timeframe_name.c_str(),
              snapshot.timeframe_name.size() + 1);
}

void move_inline_output_to(NkbApiDatabaseBacktestRunOutput &output,
                           InlineOutput &inline_output,
                           const NkbBacktestRuntimeResult &result,
                           std::uint64_t candle_count) {
  // Step 1: Release ownership of the candles buffer into the output.
  output.candles = inline_output.candles.release();
  output.candle_count = candle_count;
  // Step 2: Release ownership of the decisions buffer into the output.
  output.decisions = inline_output.decisions.release();
  output.decision_count = result.processed_event_count;
  // Step 3: Release ownership of the orders buffer into the output.
  output.orders = inline_output.orders.release();
  output.order_count = result.order_count;
  // Step 4: Release ownership of the fills buffer into the output.
  output.fills = inline_output.fills.release();
  output.fill_count = result.fill_count;
  // Step 5: Release ownership of the cash-flow events buffer into the output.
  output.cash_flow_events = inline_output.cash_flow_events.release();
  output.cash_flow_event_count = result.cash_flow_count;
}

// === Per-mode dispatchers ==================================================

std::int32_t dispatch_inline_result(
    NkbApiDatabaseBacktestRunOutput &output,
    const repository::MarketDataSnapshot &snapshot,
    const RuntimeBuffers &buffers, const NkbBacktestRuntimeResult &result,
    std::uint64_t candle_count) {
  // Step 1: Build the owned inline buffers from the runtime state.
  InlineOutput inline_output =
      build_inline_output(snapshot, buffers, result);
  // Step 2: Reset the output to a clean slate before populating it.
  output = {};
  // Step 3: Transfer ownership of the inline buffers into the output.
  move_inline_output_to(output, inline_output, result, candle_count);
  // Step 4: Fill in the summary and contract metadata.
  fill_result_and_metadata(output, result, snapshot);
  // Step 5: Inline export succeeded.
  return NKB_STATUS_OK;
}

std::int32_t dispatch_persisted_result(
    Database &database, NkbApiDatabaseBacktestRunOutput &output,
    const NkbApiDatabaseBacktestRunInput &input,
    const repository::MarketDataSnapshot &snapshot,
    const NkbBacktestRuntimeConfig &config,
    const NkbBacktestRuntimeResult &result, const RuntimeBuffers &buffers) {
  // Step 1: Persist the runtime result under the requested pair_run_id.
  const auto status =
      persist_result(database, input, snapshot, config, result, buffers);
  if (status != NKB_STATUS_OK) {
    return status;
  }
  // Step 2: Reset the output to a clean slate.
  output = {};
  // Step 3: Fill in the summary and contract metadata for the caller.
  fill_result_and_metadata(output, result, snapshot);
  // Step 4: Persisted dispatch succeeded.
  return NKB_STATUS_OK;
}

// === Request parsing (jvalue -> native input) ==============================

// String ownership: NkbApiDatabaseBacktestRunInput only stores const char*,
// so the strings must live for the duration of the action.
struct ParsedRequest {
  std::string host;
  std::string username;
  std::string password;
  std::string database;
  std::string from;
  std::string to;
  std::string execution_config_json;
  NkbApiDatabaseBacktestRunInput input{};

  ParsedRequest() = default;
  ParsedRequest(const ParsedRequest &) = delete; // input stores pointers
  ParsedRequest &operator=(const ParsedRequest &) = delete;
};

// Only these two helpers touch the iguana API. Adjust here if
// the jvalue/jobject method names differ in your iguana version.
std::expected<std::string, std::int32_t> read_string(
    const iguana::jvalue &root, const std::string &key) {
  // Step 1: Look up the field inside the JSON object.
  const auto &object = root.get<iguana::jobject>();
  const auto it = object.find(key);
  // Step 2: Reject missing or non-string values.
  if (it == object.end() || !it->second.is<std::string>()) {
    return std::unexpected(NKB_STATUS_INVALID_ARGUMENT);
  }
  // Step 3: Return the string payload.
  return it->second.get<std::string>();
}

std::expected<std::uint64_t, std::int32_t> read_u64(
    const iguana::jvalue &root, const std::string &key) {
  // Step 1: Look up the field inside the JSON object.
  const auto &object = root.get<iguana::jobject>();
  const auto it = object.find(key);
  // Step 2: Reject missing or non-numeric values.
  if (it == object.end() || !it->second.is<double>()) {
    return std::unexpected(NKB_STATUS_INVALID_ARGUMENT);
  }
  // Step 3: Read the numeric value and reject negative results.
  const auto value = it->second.get<double>();
  if (value < 0) {
    return std::unexpected(NKB_STATUS_INVALID_ARGUMENT);
  }
  // Step 4: Convert to the unsigned 64-bit integer type.
  return static_cast<std::uint64_t>(value);
}

std::int32_t parse_request(const iguana::jvalue &root, ParsedRequest &out) {
  // Step 1: Enumerate the required free-text fields and their target storage.
  const std::array<std::pair<std::string *, const char *>, 6> text_fields{{
      {&out.host, "host"},
      {&out.username, "username"},
      {&out.password, "password"},
      {&out.database, "database"},
      {&out.from, "from"},
      {&out.to, "to"},
  }};
  // Step 2: Copy each required string field into its storage slot.
  for (const auto &[destination, key] : text_fields) {
    auto value = read_string(root, key);
    if (!value) {
      return value.error();
    }
    *destination = std::move(*value);
  }

  // Step 3: Read the required numeric identifier fields.
  const auto market_pair_id = read_u64(root, "market_pair_id");
  const auto timeframe_type_id = read_u64(root, "timeframe_type_id");
  const auto port = read_u64(root, "port");
  const auto pair_run_id = read_u64(root, "pair_run_id");
  if (!market_pair_id || !timeframe_type_id || !port) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  // Step 4: Populate the ABI input with pointers into the parsed storage.
  auto &input = out.input;
  input.host = out.host.c_str();
  input.username = out.username.c_str();
  input.password = out.password.c_str();
  input.database = out.database.c_str();
  input.from = out.from.c_str();
  input.to = out.to.c_str();
  input.market_pair_id = *market_pair_id;
  input.timeframe_type_id = *timeframe_type_id;
  input.port = *port;
  // pair_run_id is optional: absent / 0 means inline mode.
  input.pair_run_id = pair_run_id ? *pair_run_id : 0;

  // Step 5: In persist mode, require the execution config JSON payload.
  if (input.pair_run_id != 0) {
    auto config_json = read_string(root, "execution_config_json");
    if (!config_json) {
      return config_json.error();
    }
    out.execution_config_json = std::move(*config_json);
    input.execution_config_json = out.execution_config_json.c_str();
  }

  // TODO: populate input.config (NkbBacktestRuntimeConfig) from root["config"].
  // Step 6: Request parsing completed successfully.
  return NKB_STATUS_OK;
}

// === Core execution ========================================================

std::int32_t execute(const NkbApiRequest &request, NkbApiResponse &response) {
  // Phase 1: VALIDATE
  // Step 1a: Validate that request/response shapes match the expected ABI.
  if (auto s = validate_request_shapes(request, response);
      s != NKB_STATUS_OK) {
    return s;
  }
  // Step 1b: Reinterpret opaque pointers as the expected concrete types.
  const auto &input =
      *static_cast<const NkbApiDatabaseBacktestRunInput *>(request.input);
  auto &output =
      *static_cast<NkbApiDatabaseBacktestRunOutput *>(response.output);
  // Step 1c: Validate the input field values.
  if (auto s = validate_input(input); s != NKB_STATUS_OK) {
    return s;
  }

  // Phase 2: LOAD
  // Step 2a: Open the database connection.
  Database database;
  repository::connect(database, make_connection(input));
  // Step 2b: Load the market data snapshot from the database.
  auto loaded = load_snapshot(database, input);
  if (!loaded) {
    return loaded.error();
  }
  const auto snapshot = std::move(*loaded);
  // Step 2c: Validate the loaded snapshot before proceeding.
  if (auto s = validate_snapshot(snapshot, output); s != NKB_STATUS_OK) {
    return s;
  }
  // Step 2d: Cache the candle count for buffer sizing.
  const auto candle_count =
      static_cast<std::uint64_t>(snapshot.candles.size());

  // Phase 3: TRANSFORM
  // Step 3a: Enrich the runtime config from contract metadata.
  auto config = enrich_config(input.config, snapshot);
  // Step 3b: Build the optional strategy context.
  auto context = build_strategy_context(
      snapshot, input.config.market_context_enabled != 0);
  // Step 3c: Attach the strategy context spans to the config.
  attach_strategy_context(config, context);

  // Phase 4: EXECUTE
  // Step 4a: Allocate the runtime buffers sized to the loaded candles.
  RuntimeBuffers buffers;
  if (auto s = allocate_runtime_buffers(candle_count, config, buffers);
      s != NKB_STATUS_OK) {
    return s;
  }
  // Step 4b: Size the cash-flow events buffer to the loaded cash flows.
  buffers.cash_flow_events.resize(snapshot.cash_flows.size());
  // Step 4c: Run the runtime backtest into the prepared buffers.
  NkbBacktestRuntimeResult result{};
  if (auto s = run_with_buffers(snapshot, config, buffers, result);
      s != NKB_STATUS_OK) {
    return s;
  }

  // Phase 5: OUTPUT
  // Step 5a: Dispatch into either the persisted or inline output mode.
  const auto status =
      input.pair_run_id != 0
          ? dispatch_persisted_result(database, output, input, snapshot,
                                      config, result, buffers)
          : dispatch_inline_result(output, snapshot, buffers, result,
                                   candle_count);
  if (status != NKB_STATUS_OK) {
    return status;
  }
  // Step 5b: Report the actual serialized output size to the caller.
  response.output_size = sizeof(output);
  return NKB_STATUS_OK;
}

} // namespace

// === Entrypoint (called by BacktestRoute) ==================================

int run_database_backtest_action(const iguana::jvalue &root,
                                 std::string_view execution_key) {
  // Step 1: Parse the JSON request into the native input storage.
  ParsedRequest parsed;
  if (auto s = parse_request(root, parsed); s != NKB_STATUS_OK) {
    return s;
  }

  // Step 2: Prepare the ABI request/response wrappers.
  NkbApiDatabaseBacktestRunOutput output{};
  NkbApiRequest request{};
  request.input = &parsed.input;
  request.input_size = sizeof(parsed.input);
  NkbApiResponse response{};
  response.output = &output;
  response.output_capacity = sizeof(output);

  // Step 3: Execute the backtest pipeline.
  const auto status = execute(request, response);
  if (status != NKB_STATUS_OK) {
    return s;
  }

  // TODO: hand `output` to the Kernel response sink using execution_key.
  // Inline mode: buffer candles/decisions/orders/fills/cash_flow_events from
  // malloc and must be free()'d by the next owner.
  (void)execution_key;
  // Step 4: Report success.
  return NKB_STATUS_OK;
}

int prepare_database_backtest_call(const iguana::jvalue &root,
                                   DatabaseBacktestCall &call) {
  // Step 1: Delegate to the shared request parser.
  return parse_request(root, call.parsed);
}

int run_database_backtest_action(const iguana::jvalue &root,
                                 std::string_view execution_key) {
  // Step 1: Prepare the parsed call and the ABI request/response holders.
  ParsedBacktestCall call;
  if (auto s = prepare_database_backtest_call(root, call); s != NKB_STATUS_OK) {
    return s;
  }
  NkbApiRequest   &request  = call.request;
  NkbApiResponse  &response = call.response;
  NkbApiDatabaseBacktestRunOutput &output = call.output;
  const auto &input =
      *static_cast<const NkbApiDatabaseBacktestRunInput *>(request.input);

  // Phase 1: VALIDATE
  // Step 1a: Validate the ABI shapes.
  if (auto s = validate_request_shapes(request, response); s != NKB_STATUS_OK) {
    return s;
  }
  // Step 1b: Validate the input field values.
  if (auto s = validate_input(input); s != NKB_STATUS_OK) {
    return s;
  }

  // Phase 2: LOAD
  // Step 2a: Open the database connection.
  Database database;
  repository::connect(database, make_connection(input));
  // Step 2b: Load the market data snapshot.
  auto loaded = load_snapshot(database, input);
  if (!loaded) {
    return loaded.error();
  }
  const auto snapshot = std::move(*loaded);
  // Step 2c: Validate the loaded snapshot.
  if (auto s = validate_snapshot(snapshot, output); s != NKB_STATUS_OK) {
    return s;
  }
  // Step 2d: Cache the candle count.
  const auto candle_count =
      static_cast<std::uint64_t>(snapshot.candles.size());

  // Phase 3: TRANSFORM
  // Step 3a: Enrich the runtime config from contract metadata.
  auto config = enrich_config(input.config, snapshot);
  // Step 3b: Build the optional strategy context.
  auto context = build_strategy_context(
      snapshot, input.config.market_context_enabled != 0);
  // Step 3c: Attach the strategy context spans to the config.
  attach_strategy_context(config, context);

  // Phase 4: EXECUTE
  // Step 4a: Allocate runtime buffers.
  RuntimeBuffers buffers;
  if (auto s = allocate_runtime_buffers(candle_count, config, buffers);
      s != NKB_STATUS_OK) {
    return s;
  }
  // Step 4b: Size the cash-flow events buffer.
  buffers.cash_flow_events.resize(snapshot.cash_flows.size());
  // Step 4c: Run the runtime backtest.
  NkbBacktestRuntimeResult result{};
  if (auto s = run_with_buffers(snapshot, config, buffers, result);
      s != NKB_STATUS_OK) {
    return s;
  }

  // Phase 5: OUTPUT
  // Step 5a: Dispatch into either the persisted or inline output mode.
  const auto status =
      input.pair_run_id != 0
          ? dispatch_persisted_result(database, output, input, snapshot,
                                      config, result, buffers)
          : dispatch_inline_result(output, snapshot, buffers, result,
                                   candle_count);
  if (status != NKB_STATUS_OK) {
    return status;
  }

  // TODO: hand `output` to the Kernel response sink using execution_key.
  // Inline mode: buffer candles/decisions/orders/fills/cash_flow_events
  // from malloc and must be free()'d by the next owner.
  (void)execution_key;

  // Step 5b: Report the actual serialized output size to the caller.
  response.output_size = sizeof(NkbApiDatabaseBacktestRunOutput);
  return NKB_STATUS_OK;
}

} // namespace nikaido::backtest