#include "engine/EvaluationApi.hpp"
#include "modules/backtest/Process/BacktestResultSerializer.hpp"
#include "nikaido/api.h"

#include <iguana/json_reader.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

// ════════════════════════════════════════════════════════════════════════════
// JSON helpers
// ════════════════════════════════════════════════════════════════════════════

const iguana::jvalue *member(const iguana::jvalue &value,
                             std::string_view key) {
  if (!value.is_object()) {
    return nullptr;
  }
  const auto &fields = std::get<iguana::jobject>(value);
  const auto found = fields.find(std::string(key));
  return found == fields.end() ? nullptr : &found->second;
}

const iguana::jvalue &required(const iguana::jvalue &value,
                               std::string_view key) {
  const auto *field = member(value, key);
  if (field == nullptr) {
    throw std::invalid_argument("Missing required configuration field: " +
                                std::string(key));
  }
  return *field;
}

std::string string_value(const iguana::jvalue &value, std::string_view field) {
  if (!value.is_string()) {
    throw std::invalid_argument("Configuration field must be a string: " +
                                std::string(field));
  }
  return value.get<std::string>();
}

double number_value(const iguana::jvalue &value, std::string_view field) {
  if (!value.is_number()) {
    throw std::invalid_argument("Configuration field must be numeric: " +
                                std::string(field));
  }
  const auto number = value.is_int() ? static_cast<double>(value.get<int>())
                                     : value.get<double>();
  if (!std::isfinite(number)) {
    throw std::invalid_argument("Configuration field must be finite: " +
                                std::string(field));
  }
  return number;
}

std::uint64_t unsigned_value(const iguana::jvalue &value,
                             std::string_view field) {
  const auto number = number_value(value, field);
  if (number < 0 || std::floor(number) != number ||
      number > static_cast<double>(std::numeric_limits<std::uint64_t>::max())) {
    throw std::invalid_argument(
        "Configuration field must be an unsigned integer: " +
        std::string(field));
  }
  return static_cast<std::uint64_t>(number);
}

bool bool_value(const iguana::jvalue &value, std::string_view field) {
  if (!value.is_bool()) {
    throw std::invalid_argument("Configuration field must be boolean: " +
                                std::string(field));
  }
  return value.get<bool>();
}

const iguana::jvalue &field(const iguana::jvalue &value, std::string_view key) {
  return required(value, key);
}

std::int32_t mode_code(std::string_view value,
                       std::initializer_list<std::string_view> names,
                       std::string_view field_name) {
  std::int32_t code = 0;
  for (const auto name : names) {
    if (name == value) {
      return code;
    }
    ++code;
  }
  throw std::invalid_argument("Unsupported configuration value for " +
                              std::string(field_name) + ": " +
                              std::string(value));
}

// ════════════════════════════════════════════════════════════════════════════
// Runtime config parsing
// ════════════════════════════════════════════════════════════════════════════

NkbBacktestRuntimeConfig runtime_config(const iguana::jvalue &config) {
  NkbBacktestRuntimeConfig output{};
  output.from_timestamp_micros = static_cast<std::int64_t>(
      unsigned_value(field(config, "from_micros"), "from_micros"));
  output.to_timestamp_micros = static_cast<std::int64_t>(
      unsigned_value(field(config, "to_micros"), "to_micros"));
  output.active_from_minute = static_cast<std::int32_t>(unsigned_value(
      field(config, "active_from_minute"), "active_from_minute"));
  output.active_until_minute = static_cast<std::int32_t>(unsigned_value(
      field(config, "active_until_minute"), "active_until_minute"));
  output.excluded_weekdays_mask = static_cast<std::uint32_t>(unsigned_value(
      field(config, "excluded_weekdays_mask"), "excluded_weekdays_mask"));
  output.initial_capital =
      number_value(field(config, "initial_capital"), "initial_capital");
  output.partial_fill_enabled =
      bool_value(field(config, "partial_fill_enabled"), "partial_fill_enabled");
  output.partial_fill_mode = mode_code(
      string_value(field(config, "partial_fill_mode"), "partial_fill_mode"),
      {"fixed", "volume"}, "partial_fill_mode");
  output.unfilled_order_policy =
      mode_code(string_value(field(config, "unfilled_order_policy"),
                             "unfilled_order_policy"),
                {"keep", "cancel"}, "unfilled_order_policy");
  output.partial_fill_ratio =
      number_value(field(config, "partial_fill_ratio"), "partial_fill_ratio");
  output.max_participation_rate = number_value(
      field(config, "max_participation_rate"), "max_participation_rate");
  output.slippage_enabled =
      bool_value(field(config, "slippage_enabled"), "slippage_enabled");
  output.slippage_mode =
      mode_code(string_value(field(config, "slippage_mode"), "slippage_mode"),
                {"fixed", "dynamic", "random"}, "slippage_mode");
  output.slippage_direction = mode_code(
      string_value(field(config, "slippage_direction"), "slippage_direction"),
      {"adverse_only", "random"}, "slippage_direction");
  output.slippage_distribution =
      mode_code(string_value(field(config, "slippage_distribution"),
                             "slippage_distribution"),
                {"uniform", "normal"}, "slippage_distribution");

  constexpr std::string_view numeric_fields[] = {
      "pip_size",         "fixed_slippage",    "minimum_slippage",
      "maximum_slippage", "slippage_mean",     "slippage_standard_deviation",
      "base_slippage",    "volatility_factor", "volume_impact_factor",
      "spread_factor"};
  double *numeric_targets[] = {
      &output.pip_size,
      &output.fixed_slippage,
      &output.minimum_slippage,
      &output.maximum_slippage,
      &output.slippage_mean,
      &output.slippage_standard_deviation,
      &output.base_slippage,
      &output.volatility_factor,
      &output.volume_impact_factor,
      &output.spread_factor,
  };
  for (std::size_t index = 0; index < std::size(numeric_fields); ++index) {
    *numeric_targets[index] = number_value(field(config, numeric_fields[index]),
                                           numeric_fields[index]);
  }
  const auto random_seed =
      unsigned_value(field(config, "random_seed"), "random_seed");
  if (random_seed > std::numeric_limits<std::uint32_t>::max()) {
    throw std::invalid_argument("random_seed is out of range.");
  }
  output.random_seed = static_cast<std::uint32_t>(random_seed);

  const auto &trade_costs = field(config, "trade_costs");
  output.trade_costs_enabled =
      bool_value(field(trade_costs, "enabled"), "trade_costs.enabled");
  const auto &components = field(trade_costs, "components");
  constexpr std::string_view cost_names[] = {
      "commission",      "exchange_fee", "clearing_fee", "regulatory_fee",
      "transaction_tax", "borrow_fee",   "financing_fee"};
  for (std::size_t index = 0; index < std::size(cost_names); ++index) {
    const auto &component = field(components, cost_names[index]);
    output.trade_cost_rates[index] =
        number_value(field(component, "rate"), "trade_cost.rate");
    output.trade_cost_methods[index] =
        mode_code(string_value(field(component, "method"), "trade_cost.method"),
                  {"per_order", "transaction_value_percent", "per_quantity",
                   "daily_notional_percent"},
                  "trade_cost.method");
    output.trade_cost_component_enabled[index] =
        bool_value(field(component, "enabled"), "trade_cost.enabled");
    output.trade_cost_applies_to[index] = mode_code(
        string_value(field(component, "applies_to"), "trade_cost.applies_to"),
        {"both", "entry", "exit"}, "trade_cost.applies_to");
  }
  output.market_context_enabled =
      bool_value(field(config, "include_market_context"),
                 "include_market_context");
  return output;
}

// ════════════════════════════════════════════════════════════════════════════
// Output helpers
// ════════════════════════════════════════════════════════════════════════════

std::string json_string(std::string_view value) {
  std::string output{"\""};
  for (const auto character : value) {
    if (character == '"' || character == '\\') {
      output.push_back('\\');
    }
    output.push_back(character);
  }
  output.push_back('"');
  return output;
}

int failure(std::string_view key, std::string_view code,
            std::string_view message, int exit_code) {
  std::cerr << "nikaido-engine: " << message << '\n';
  std::cout << "{\"schema_version\":1,\"execution_key\":" << json_string(key)
            << ",\"status\":\"failed\",\"error\":{\"code\":"
            << json_string(code) << ",\"message\":" << json_string(message)
            << "}}\n";
  return exit_code;
}

int print_completed(std::string_view execution_key, std::string_view result_json) {
  std::cout << "{\"schema_version\":1,\"execution_key\":"
            << json_string(execution_key)
            << ",\"status\":\"completed\",\"result\":" << result_json
            << "}\n";
  return 0;
}

// ════════════════════════════════════════════════════════════════════════════
// Environment helpers
// ════════════════════════════════════════════════════════════════════════════

std::string environment(const char *key) {
  const auto *value = std::getenv(key);
  return value == nullptr ? std::string{} : std::string(value);
}

std::string db_environment(const char *primary, const char *fallback) {
  auto value = environment(primary);
  return value.empty() ? environment(fallback) : value;
}

void load_environment_file() {
  std::ifstream input(".env");
  std::string line;
  while (std::getline(input, line)) {
    const auto first = line.find_first_not_of(" \t");
    if (first == std::string::npos || line[first] == '#') {
      continue;
    }
    const auto separator = line.find('=', first);
    if (separator == std::string::npos) {
      continue;
    }
    const auto key_end = line.find_last_not_of(" \t", separator - 1);
    const auto key = line.substr(first, key_end - first + 1);
    if (key.empty() || std::getenv(key.c_str()) != nullptr) {
      continue;
    }
    const auto value_start = line.find_first_not_of(" \t", separator + 1);
    auto value = value_start == std::string::npos ? std::string{}
                                                  : line.substr(value_start);
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t' ||
                              value.back() == '\r')) {
      value.pop_back();
    }
    if (value.size() >= 2 &&
        ((value.front() == '"' && value.back() == '"') ||
         (value.front() == '\'' && value.back() == '\''))) {
      value = value.substr(1, value.size() - 2);
    }
#if defined(_WIN32)
    _putenv_s(key.c_str(), value.c_str());
#else
    setenv(key.c_str(), value.c_str(), 0);
#endif
  }
}

// ════════════════════════════════════════════════════════════════════════════
// Native output ownership
// ════════════════════════════════════════════════════════════════════════════

struct NativeOutputDeleter {
  template <typename T> void operator()(T *value) const noexcept {
    std::free(value);
  }
};

// ════════════════════════════════════════════════════════════════════════════
// Phase support: CLI parsing
// ════════════════════════════════════════════════════════════════════════════

struct CliArguments {
  std::string command;         // "backtest" | "evaluation"
  std::string execution_key;
  std::string config_path;
};

std::optional<CliArguments> parse_cli_arguments(int argc, char **argv) {
  if (argc != 6) {
    return std::nullopt;
  }
  const std::string_view command{argv[1]};
  if (command != "backtest" && command != "evaluation") {
    return std::nullopt;
  }
  if (std::string_view(argv[2]) != "--key" ||
      std::string_view(argv[4]) != "--config") {
    return std::nullopt;
  }
  return CliArguments{std::string(command), argv[3], argv[5]};
}

std::optional<std::string> load_config_file(std::string_view path) {
  std::ifstream config_file{std::string(path), std::ios::binary};
  if (!config_file) {
    return std::nullopt;
  }
  return std::string{std::istreambuf_iterator<char>(config_file), {}};
}

bool is_valid_execution_key(std::string_view key) {
  if (key.empty() || key.size() > 96) {
    return false;
  }
  return std::all_of(key.begin(), key.end(), [](unsigned char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
           (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
  });
}

int validate_common_header(const iguana::jvalue &root,
                           std::string_view execution_key) {
  if (unsigned_value(field(root, "schema_version"), "schema_version") != 1) {
    return failure(execution_key, "unsupported_schema",
                   "The execution configuration schema is unsupported.", 2);
  }
  if (string_value(field(root, "execution_key"), "execution_key") !=
      execution_key) {
    return failure(execution_key, "execution_key_mismatch",
                   "The execution key does not match the configuration.", 2);
  }
  if (!is_valid_execution_key(execution_key)) {
    return failure(execution_key, "invalid_execution_key",
                   "The execution key has an invalid format.", 2);
  }
  return 0;
}

// ════════════════════════════════════════════════════════════════════════════
// Phase support: database environment
// ════════════════════════════════════════════════════════════════════════════

struct DatabaseEnvironment {
  std::string host;
  std::string username;
  std::string password;
  std::string database;
  unsigned int port{};
};

std::expected<DatabaseEnvironment, std::string> read_database_environment() {
  const auto port = db_environment("NIKAIDO_DB_PORT", "DB_PORT");
  const auto host = db_environment("NIKAIDO_DB_HOST", "DB_HOST");
  const auto username = db_environment("NIKAIDO_DB_USERNAME", "DB_USERNAME");
  const auto password = db_environment("NIKAIDO_DB_PASSWORD", "DB_PASSWORD");
  const auto database = db_environment("NIKAIDO_DB_DATABASE", "DB_DATABASE");
  if (host.empty() || username.empty() || database.empty() || port.empty()) {
    return std::unexpected("Native database environment is incomplete.");
  }
  unsigned int parsed_port{};
  const auto [port_end, port_error] =
      std::from_chars(port.data(), port.data() + port.size(), parsed_port);
  if (port_error != std::errc{} || port_end != port.data() + port.size() ||
      parsed_port == 0 || parsed_port > 65535) {
    return std::unexpected("Native database port is invalid.");
  }
  return DatabaseEnvironment{host, username, password, database, parsed_port};
}

// ════════════════════════════════════════════════════════════════════════════
// Phase support: backtest execution input
// ════════════════════════════════════════════════════════════════════════════

struct BacktestExecutionInput {
  DatabaseEnvironment db;
  std::uint64_t market_pair_id{};
  std::uint64_t timeframe_type_id{};
  std::uint64_t pair_run_id{};
  std::string from;
  std::string to;
  std::string execution_config_json;
  std::string base;
  std::string quote;
  NkbBacktestRuntimeConfig runtime{};
};

BacktestExecutionInput build_execution_input(const iguana::jvalue &root,
                                             DatabaseEnvironment db) {
  BacktestExecutionInput execution;
  execution.db = std::move(db);
  execution.market_pair_id =
      unsigned_value(field(root, "market_pair_id"), "market_pair_id");
  execution.timeframe_type_id =
      unsigned_value(field(root, "timeframe_type_id"), "timeframe_type_id");
  execution.pair_run_id =
      unsigned_value(field(root, "pair_run_id"), "pair_run_id");
  execution.from = string_value(field(root, "from"), "from");
  execution.to = string_value(field(root, "to"), "to");
  execution.execution_config_json = string_value(
      field(root, "execution_config_json"), "execution_config_json");
  execution.base = string_value(field(root, "base"), "base");
  execution.quote = string_value(field(root, "quote"), "quote");
  execution.runtime = runtime_config(field(root, "runtime"));
  return execution;
}

// ════════════════════════════════════════════════════════════════════════════
// Phase support: native backtest execution
// ════════════════════════════════════════════════════════════════════════════

struct NativeExecutionResult {
  std::int32_t status{};
  NkbApiDatabaseBacktestRunOutput output{};

  // Ownership of malloc'd buffers (deleter = std::free)
  std::unique_ptr<NkbBacktestInputCandle, NativeOutputDeleter> candles;
  std::unique_ptr<NkbBacktestRuntimeDecision, NativeOutputDeleter> decisions;
  std::unique_ptr<NkbBacktestRuntimeOrder, NativeOutputDeleter> orders;
  std::unique_ptr<NkbBacktestRuntimeFill, NativeOutputDeleter> fills;
  std::unique_ptr<NkbBacktestRuntimeCashFlow, NativeOutputDeleter> cash_flows;
};

NativeExecutionResult execute_native_backtest(
    const BacktestExecutionInput &execution) {
  // NkbApiDatabaseBacktestRunInput menunjuk ke string milik `execution`.
  // Bangun di sini agar pointer valid selama panggilan nikaido_execute.
  NkbApiDatabaseBacktestRunInput input{};
  input.host = execution.db.host.c_str();
  input.username = execution.db.username.c_str();
  input.password = execution.db.password.c_str();
  input.database = execution.db.database.c_str();
  input.port = execution.db.port;
  input.market_pair_id = execution.market_pair_id;
  input.timeframe_type_id = execution.timeframe_type_id;
  input.pair_run_id = execution.pair_run_id;
  input.from = execution.from.c_str();
  input.to = execution.to.c_str();
  input.execution_config_json =
      execution.pair_run_id == 0 ? nullptr
                                 : execution.execution_config_json.c_str();
  input.config = execution.runtime;

  NkbApiRequest request{};
  request.version = NKB_API_VERSION;
  request.module = NKB_API_MODULE_BACKTEST;
  request.operation = NKB_API_OPERATION_RUN_DATABASE_BACKTEST;
  request.input = &input;
  request.input_size = sizeof(input);

  NkbApiResponse response{};
  NativeExecutionResult result;
  response.output = &result.output;
  response.output_capacity = sizeof(result.output);

  result.status = nikaido_execute(&request, &response);

  // Transfer ownership of malloc'd buffers ke unique_ptr, apapun statusnya.
  result.candles.reset(result.output.candles);
  result.decisions.reset(result.output.decisions);
  result.orders.reset(result.output.orders);
  result.fills.reset(result.output.fills);
  result.cash_flows.reset(result.output.cash_flow_events);
  return result;
}

// ════════════════════════════════════════════════════════════════════════════
// Phase support: result serialization
// ════════════════════════════════════════════════════════════════════════════

std::string build_persisted_summary(const NativeExecutionResult &result) {
  return "{\"persisted\":true,\"ending_capital\":" +
         std::to_string(result.output.result.ending_capital) +
         ",\"realized_profit_loss\":" +
         std::to_string(result.output.result.realized_profit_loss) + "}";
}

std::string build_inline_result(const BacktestExecutionInput &execution,
                                const NativeExecutionResult &result) {
  nikaido::backtest::repository::MarketDataSnapshot snapshot{};
  snapshot.market_pair_id = execution.market_pair_id;
  snapshot.base = execution.base;
  snapshot.quote = execution.quote;
  snapshot.timeframe_name = result.output.timeframe_name;
  snapshot.quantity_unit = result.output.quantity_unit == 0   ? "units"
                           : result.output.quantity_unit == 1 ? "contract"
                                                              : "lot";
  snapshot.contract_size = result.output.contract_size;
  snapshot.tick_size = result.output.tick_size;
  snapshot.tick_value = result.output.tick_value;
  snapshot.minimum_quantity = result.output.minimum_quantity;
  snapshot.quantity_step = result.output.quantity_step;
  snapshot.initial_margin_rate = result.output.initial_margin_rate;
  snapshot.candles.assign(result.candles.get(),
                          result.candles.get() + result.output.candle_count);

  return nikaido::backtest::process::serialize_persisted_result(
      snapshot, execution.timeframe_type_id, execution.from, execution.to,
      execution.execution_config_json, execution.runtime, result.output.result,
      std::span(result.decisions.get(), result.output.decision_count),
      std::span(result.orders.get(), result.output.order_count),
      std::span(result.fills.get(), result.output.fill_count),
      std::span(result.cash_flows.get(), result.output.cash_flow_event_count));
}

std::string build_result_json(const BacktestExecutionInput &execution,
                              const NativeExecutionResult &result) {
  if (execution.pair_run_id != 0) {
    return build_persisted_summary(result);
  }
  return build_inline_result(execution, result);
}

// ════════════════════════════════════════════════════════════════════════════
// Phase support: native status → CLI error code
// ════════════════════════════════════════════════════════════════════════════

std::string_view native_status_code(std::int32_t status) {
  switch (status) {
  case NKB_STATUS_INVALID_CONTRACT_SPECIFICATION:
    return "invalid_contract";
  case NKB_STATUS_NO_MARKET_DATA:
    return "no_market_data";
  default:
    return "execution_failed";
  }
}

// ════════════════════════════════════════════════════════════════════════════
// Command: evaluation
// ════════════════════════════════════════════════════════════════════════════

int run_evaluation_command(const iguana::jvalue &root,
                           std::string_view execution_key) {
  // ── Phase 1: EXECUTE EVALUATION API ──────────────
  const auto evaluation = nikaido::engine::run_evaluation_api(root);
  if (evaluation.status != NKB_STATUS_OK) {
    return failure(execution_key, evaluation.code, evaluation.message, 1);
  }

  // ── Phase 2: PRINT OUTPUT ────────────────────────
  return print_completed(execution_key, evaluation.result_json);
}

// ════════════════════════════════════════════════════════════════════════════
// Command: backtest
// ════════════════════════════════════════════════════════════════════════════

int run_backtest_command(const iguana::jvalue &root,
                         std::string_view execution_key) {
  // ── Phase 1: RESOLVE DATABASE ENVIRONMENT ────────
  load_environment_file();
  auto db = read_database_environment();
  if (!db) {
    return failure(execution_key, "database_configuration", db.error(), 2);
  }

  // ── Phase 2: BUILD EXECUTION INPUT ───────────────
  const auto execution = build_execution_input(root, std::move(*db));

  // ── Phase 3: EXECUTE NATIVE BACKTEST ─────────────
  auto result = execute_native_backtest(execution);
  if (result.status != NKB_STATUS_OK) {
    return failure(execution_key, native_status_code(result.status),
                   "Native backtest execution failed with status " +
                       std::to_string(result.status) + ".",
                   1);
  }

  // ── Phase 4: SERIALIZE RESULT ────────────────────
  const auto result_json = build_result_json(execution, result);

  // ── Phase 5: PRINT OUTPUT ────────────────────────
  return print_completed(execution_key, result_json);
}

} // namespace

// ════════════════════════════════════════════════════════════════════════════
// Entry point
// ════════════════════════════════════════════════════════════════════════════

int main(int argc, char **argv) {
  std::string execution_key;
  try {
    // ── Phase 1: PARSE CLI ARGUMENTS ─────────────────
    auto args = parse_cli_arguments(argc, argv);
    if (!args) {
      return failure(
          "", "invalid_arguments",
          "Usage: nikaido-engine <backtest|evaluation> --key <key> --config <file>",
          2);
    }
    execution_key = args->execution_key;

    // ── Phase 2: LOAD CONFIG FILE ────────────────────
    auto config_text = load_config_file(args->config_path);
    if (!config_text) {
      return failure(execution_key, "config_unavailable",
                     "The execution configuration could not be opened.", 2);
    }
    iguana::jvalue root;
    iguana::parse(root, *config_text);

    // ── Phase 3: VALIDATE COMMON HEADER ──────────────
    if (const auto code = validate_common_header(root, execution_key);
        code != 0) {
      return code;
    }

    // ── Phase 4: DISPATCH COMMAND ────────────────────
    if (args->command == "evaluation") {
      return run_evaluation_command(root, execution_key);
    }
    return run_backtest_command(root, execution_key);
  } catch (const std::exception &exception) {
    return failure(execution_key, "invalid_configuration", exception.what(), 2);
  } catch (...) {
    return failure(execution_key, "internal_error",
                   "An unexpected native engine failure occurred.", 1);
  }
}