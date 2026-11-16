#include "EvaluationApi.hpp"

#include "nikaido/api.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace nikaido::engine {
namespace {

// ════════════════════════════════════════════════════════════════════════════
// JSON input helpers
// ════════════════════════════════════════════════════════════════════════════

const iguana::jvalue &required(const iguana::jvalue &value,
                               std::string_view key) {
  if (!value.is_object()) {
    throw std::invalid_argument("API input must be a JSON object.");
  }
  const auto &fields = std::get<iguana::jobject>(value);
  const auto found = fields.find(std::string(key));
  if (found == fields.end()) {
    throw std::invalid_argument("Missing API input field: " + std::string(key));
  }
  return found->second;
}

std::string string_value(const iguana::jvalue &value,
                         std::string_view field) {
  if (!value.is_string()) {
    throw std::invalid_argument("API field must be a string: " +
                                std::string(field));
  }
  return value.get<std::string>();
}

double number_value(const iguana::jvalue &value, std::string_view field) {
  if (!value.is_number()) {
    throw std::invalid_argument("API field must be numeric: " +
                                std::string(field));
  }
  const auto number = value.is_int() ? static_cast<double>(value.get<int>())
                                     : value.get<double>();
  if (!std::isfinite(number)) {
    throw std::invalid_argument("API field must be finite: " +
                                std::string(field));
  }
  return number;
}

std::uint64_t unsigned_value(const iguana::jvalue &value,
                             std::string_view field) {
  const auto number = number_value(value, field);
  if (number < 0 || std::floor(number) != number ||
      number >= std::ldexp(1.0, std::numeric_limits<std::uint64_t>::digits)) {
    throw std::invalid_argument("API field must be an unsigned integer: " +
                                std::string(field));
  }
  return static_cast<std::uint64_t>(number);
}

bool bool_value(const iguana::jvalue &value, std::string_view field) {
  if (!value.is_bool()) {
    throw std::invalid_argument("API field must be boolean: " +
                                std::string(field));
  }
  return value.get<bool>();
}

// ════════════════════════════════════════════════════════════════════════════
// JSON output helpers
// ════════════════════════════════════════════════════════════════════════════

std::string number(double value) {
  if (!std::isfinite(value)) {
    return "null";
  }
  char buffer[64]{};
  const auto [end, error] = std::to_chars(
      buffer, buffer + sizeof(buffer), value, std::chars_format::general,
      std::numeric_limits<double>::max_digits10);
  if (error != std::errc{}) {
    throw std::runtime_error("Unable to serialize native evaluation number.");
  }
  return std::string(buffer, end);
}

// Output identik dengan lambda metrics_json() yang sebelumnya diduplikasi
// di session_stress dan persisted_stress.
std::string stress_metrics_json(const NkbStressMetrics &metrics) {
  std::string json = "{\"hasProfitFactor\":";
  json += metrics.has_profit_factor == 1 ? "true" : "false";
  json += ",\"values\":[";
  for (std::size_t index = 0; index < std::size(metrics.values); ++index) {
    if (index != 0) {
      json.push_back(',');
    }
    json += number(metrics.values[index]);
  }
  json += "]}";
  return json;
}

// ════════════════════════════════════════════════════════════════════════════
// Native buffer helpers
// ════════════════════════════════════════════════════════════════════════════

std::size_t buffer_size(std::uint64_t capacity) {
  if (capacity > std::numeric_limits<std::size_t>::max()) {
    throw std::length_error(
        "Native evaluation response exceeds addressable memory.");
  }
  return static_cast<std::size_t>(capacity);
}

std::uint64_t grow_buffer(std::uint64_t current, std::uint64_t required) {
  const auto maximum =
      static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max());
  if (current >= maximum) {
    throw std::length_error(
        "Native evaluation response exceeds addressable memory.");
  }
  const auto doubled = current > maximum / 2 ? maximum : current * 2;
  const auto next = std::max(doubled, required);
  if (next <= current || next > maximum) {
    throw std::length_error(
        "Native evaluation response exceeds addressable memory.");
  }
  return next;
}

// ════════════════════════════════════════════════════════════════════════════
// Database configuration
// ════════════════════════════════════════════════════════════════════════════

struct Database {
  std::string host;
  std::string username;
  std::string password;
  std::string database;
  std::uint32_t port{};

  explicit Database(const iguana::jvalue &input) {
    const auto &credentials = required(input, "database");
    host = string_value(required(credentials, "host"), "database.host");
    username =
        string_value(required(credentials, "username"), "database.username");
    password =
        string_value(required(credentials, "password"), "database.password");
    database =
        string_value(required(credentials, "database"), "database.database");
    const auto port_value =
        unsigned_value(required(credentials, "port"), "database.port");
    if (host.empty() || username.empty() || database.empty() ||
        port_value == 0 || port_value > 65535) {
      throw std::invalid_argument(
          "Native database environment is incomplete or invalid.");
    }
    port = static_cast<std::uint32_t>(port_value);
  }
};

// ════════════════════════════════════════════════════════════════════════════
// Error translation
// ════════════════════════════════════════════════════════════════════════════

class ApiFailure final : public std::runtime_error {
public:
  ApiFailure(std::int32_t status, std::string message)
      : std::runtime_error(std::move(message)), status(status) {}

  std::int32_t status;
};

std::string status_code(std::int32_t status) {
  switch (status) {
  case NKB_STATUS_NO_EVALUATION_RESULTS:
    return "no_evaluation_results";
  case NKB_STATUS_NO_CLOSED_EVALUATION_TRADES:
    return "no_closed_trades";
  case NKB_STATUS_INVALID_EVALUATION_TRADE:
    return "invalid_evaluation_trade";
  case NKB_STATUS_EVALUATION_WORKLOAD_LIMIT_EXCEEDED:
    return "evaluation_workload_limit";
  case NKB_STATUS_NO_OBSERVED_SPREAD:
    return "no_observed_spread";
  case NKB_STATUS_INVALID_VALUE:
    return "invalid_value";
  default:
    return status == NKB_STATUS_OK ? "ok" : "native_failure";
  }
}

EvaluationApiResult api_error(std::int32_t status,
                              std::string_view operation) {
  if (status == NKB_STATUS_EVALUATION_WORKLOAD_LIMIT_EXCEEDED) {
    return {status, status_code(status),
            "Overall evaluation results exceed the 16 MiB safety limit.", {}};
  }
  return {status, status_code(status),
          "Native " + std::string(operation) + " failed with status " +
              std::to_string(status) + ".",
          {}};
}

void throw_api_error(std::int32_t status, std::string_view operation) {
  const auto error = api_error(status, operation);
  throw ApiFailure(error.status, error.message);
}

// ════════════════════════════════════════════════════════════════════════════
// Native call helper
// ════════════════════════════════════════════════════════════════════════════

template <typename Input, typename Output>
std::int32_t execute_api(std::uint32_t operation, const Input &input,
                         Output &output, std::uint64_t *output_size = nullptr) {
  NkbApiRequest request{};
  request.version = NKB_API_VERSION;
  request.module = NKB_API_MODULE_EVALUATION;
  request.operation = operation;
  request.input = &input;
  request.input_size = sizeof(input);
  NkbApiResponse response{};
  response.output = &output;
  response.output_capacity = sizeof(output);
  const auto status = nikaido_execute(&request, &response);
  if (output_size != nullptr) {
    *output_size = response.output_size;
  }
  return status;
}

// ════════════════════════════════════════════════════════════════════════════
// Operation: evaluation_page  (persisted)
// ════════════════════════════════════════════════════════════════════════════

std::string evaluation_page(const iguana::jvalue &input,
                            const Database &database) {
  const auto run_id = unsigned_value(required(input, "run_id"), "run_id");
  const auto pair_run_id =
      unsigned_value(required(input, "pair_run_id"), "pair_run_id");
  const auto page = unsigned_value(required(input, "page"), "page");
  const auto page_size =
      unsigned_value(required(input, "page_size"), "page_size");
  const auto cluster_count =
      unsigned_value(required(input, "cluster_count"), "cluster_count");
  const auto selected_cluster =
      unsigned_value(required(input, "selected_cluster"), "selected_cluster");
  const auto configuration =
      string_value(required(input, "configuration_json"), "configuration_json");
  const auto market_type_name =
      string_value(required(input, "market_type_name"), "market_type_name");

  NkbApiPersistedEvaluationPageInput native_input{};
  native_input.host = database.host.c_str();
  native_input.username = database.username.c_str();
  native_input.password = database.password.c_str();
  native_input.database = database.database.c_str();
  native_input.configuration_json = configuration.c_str();
  native_input.market_type_name = market_type_name.c_str();
  native_input.port = database.port;
  native_input.run_id = run_id;
  native_input.pair_run_id = pair_run_id;
  native_input.page = static_cast<std::uint32_t>(page);
  native_input.page_size = static_cast<std::uint32_t>(page_size);
  native_input.cluster_count = static_cast<std::uint32_t>(cluster_count);
  native_input.selected_cluster = static_cast<std::uint32_t>(selected_cluster);

  std::uint64_t capacity = 8 * 1024 * 1024;
  while (true) {
    std::vector<char> json(buffer_size(capacity));
    NkbApiPersistedEvaluationPageOutput output{};
    output.json = json.data();
    output.json_capacity = capacity;
    std::uint64_t output_size{};
    const auto status =
        execute_api(NKB_API_OPERATION_LOAD_PERSISTED_EVALUATION_PAGE,
                    native_input, output, &output_size);
    if (status == NKB_STATUS_OVERFLOW) {
      const auto required =
          output_size < std::numeric_limits<std::uint64_t>::max()
              ? output_size + 1
              : output_size;
      capacity = grow_buffer(capacity, required);
      continue;
    }
    if (status != NKB_STATUS_OK) {
      throw_api_error(status, "evaluation page");
    }
    return std::string(json.data(), static_cast<std::size_t>(output_size));
  }
}

// ════════════════════════════════════════════════════════════════════════════
// Operation: session_evaluation_page  (in-memory)
// ════════════════════════════════════════════════════════════════════════════

std::string session_evaluation_page(const iguana::jvalue &input) {
  const auto result_json =
      string_value(required(input, "result_json"), "result_json");
  NkbApiSessionEvaluationPageInput native_input{
      .result_json = result_json.c_str(),
      .page = static_cast<std::uint32_t>(
          unsigned_value(required(input, "page"), "page")),
      .page_size = static_cast<std::uint32_t>(
          unsigned_value(required(input, "page_size"), "page_size")),
      .cluster_count = static_cast<std::uint32_t>(
          unsigned_value(required(input, "cluster_count"), "cluster_count")),
      .selected_cluster = static_cast<std::uint32_t>(unsigned_value(
          required(input, "selected_cluster"), "selected_cluster")),
  };
  std::uint64_t capacity = 8 * 1024 * 1024;
  while (true) {
    std::vector<char> json(buffer_size(capacity));
    NkbApiSessionEvaluationPageOutput output{
        .json = json.data(),
        .json_capacity = capacity,
    };
    std::uint64_t output_size{};
    const auto status =
        execute_api(NKB_API_OPERATION_BUILD_SESSION_EVALUATION_PAGE,
                    native_input, output, &output_size);
    if (status == NKB_STATUS_OVERFLOW) {
      capacity = grow_buffer(capacity, output_size + 1);
      continue;
    }
    if (status != NKB_STATUS_OK) {
      throw_api_error(status, "session evaluation page");
    }
    return std::string(json.data(), static_cast<std::size_t>(output_size));
  }
}

// ════════════════════════════════════════════════════════════════════════════
// Operation: session_stress
// ════════════════════════════════════════════════════════════════════════════

std::string session_stress(const iguana::jvalue &input) {
  const auto result_json =
      string_value(required(input, "result_json"), "result_json");
  NkbApiSessionStressMetricsInput native_input{
      .result_json = result_json.c_str(),
      .stress_parameter =
          number_value(required(input, "stress_parameter"), "stress_parameter"),
  };
  NkbApiSessionStressMetricsOutput output{};
  const auto status = execute_api(
      NKB_API_OPERATION_CALCULATE_SESSION_STRESS_METRICS, native_input, output);
  if (status != NKB_STATUS_OK) {
    throw_api_error(status, "session stress metrics");
  }
  return "{\"baseline\":" + stress_metrics_json(output.baseline) +
         ",\"scenario\":" + stress_metrics_json(output.scenario) + "}";
}

// ════════════════════════════════════════════════════════════════════════════
// Operation: session_spread_stress
// ════════════════════════════════════════════════════════════════════════════

std::string session_spread_stress(const iguana::jvalue &input) {
  const auto result_json =
      string_value(required(input, "result_json"), "result_json");
  auto capacity = unsigned_value(required(input, "output_capacity_limit"),
                                 "output_capacity_limit");
  if (capacity == 0) {
    throw std::invalid_argument(
        "Session spread-stress output limit is invalid.");
  }
  NkbApiSessionSpreadStressInput native_input{
      .result_json = result_json.c_str(),
      .addition_pips =
          number_value(required(input, "addition_pips"), "addition_pips"),
      .synthetic_spread =
          bool_value(required(input, "synthetic"), "synthetic") ? 1 : 0,
      .output_capacity_limit = capacity,
  };
  while (true) {
    std::vector<char> json(buffer_size(capacity));
    NkbApiSessionSpreadStressOutput output{
        .json = json.data(),
        .json_capacity = capacity,
    };
    std::uint64_t output_size{};
    const auto status =
        execute_api(NKB_API_OPERATION_CALCULATE_SESSION_SPREAD_STRESS,
                    native_input, output, &output_size);
    if (status == NKB_STATUS_OVERFLOW) {
      capacity = grow_buffer(capacity, output_size + 1);
      native_input.output_capacity_limit = capacity;
      continue;
    }
    if (status != NKB_STATUS_OK) {
      throw_api_error(status, "session spread stress");
    }
    return std::string(json.data(), static_cast<std::size_t>(output_size));
  }
}

// ════════════════════════════════════════════════════════════════════════════
// Operation: persisted_stress
// ════════════════════════════════════════════════════════════════════════════

std::string persisted_stress(const iguana::jvalue &input,
                             const Database &database) {
  const auto run_id = unsigned_value(required(input, "run_id"), "run_id");
  const auto pair_run_id =
      unsigned_value(required(input, "pair_run_id"), "pair_run_id");
  const auto stress_parameter =
      number_value(required(input, "stress_parameter"), "stress_parameter");
  const auto configuration =
      string_value(required(input, "configuration_json"), "configuration_json");
  const auto market_type_name =
      string_value(required(input, "market_type_name"), "market_type_name");
  NkbPersistedStressMetricsInput native_input{};
  native_input.host = database.host.c_str();
  native_input.username = database.username.c_str();
  native_input.password = database.password.c_str();
  native_input.database = database.database.c_str();
  native_input.configuration_json =
      configuration.empty() ? nullptr : configuration.c_str();
  native_input.market_type_name =
      market_type_name.empty() ? nullptr : market_type_name.c_str();
  native_input.port = database.port;
  native_input.run_id = run_id;
  native_input.pair_run_id = pair_run_id;
  native_input.stress_parameter = stress_parameter;
  NkbPersistedStressMetricsOutput output{};
  const auto status = execute_api(
      NKB_API_OPERATION_CALCULATE_PERSISTED_STRESS_METRICS, native_input,
      output);
  if (status != NKB_STATUS_OK) {
    throw_api_error(status, "persisted stress metrics");
  }
  return "{\"baseline\":" + stress_metrics_json(output.baseline) +
         ",\"scenario\":" + stress_metrics_json(output.scenario) + "}";
}

// ════════════════════════════════════════════════════════════════════════════
// Operation: persisted_spread_stress
// ════════════════════════════════════════════════════════════════════════════

std::string persisted_spread_stress(const iguana::jvalue &input,
                                    const Database &database) {
  const auto configuration =
      string_value(required(input, "configuration_json"), "configuration_json");
  const auto market_type_name =
      string_value(required(input, "market_type_name"), "market_type_name");
  auto capacity = unsigned_value(
      required(input, "output_capacity_limit"), "output_capacity_limit");
  if (capacity == 0) {
    throw std::invalid_argument("Spread-stress output limit is invalid.");
  }
  NkbPersistedSpreadStressInput native_input{};
  native_input.host = database.host.c_str();
  native_input.username = database.username.c_str();
  native_input.password = database.password.c_str();
  native_input.database = database.database.c_str();
  native_input.configuration_json =
      configuration.empty() ? nullptr : configuration.c_str();
  native_input.market_type_name =
      market_type_name.empty() ? nullptr : market_type_name.c_str();
  native_input.port = database.port;
  native_input.run_id =
      unsigned_value(required(input, "run_id"), "run_id");
  native_input.pair_run_id =
      unsigned_value(required(input, "pair_run_id"), "pair_run_id");
  native_input.addition_pips =
      number_value(required(input, "addition_pips"), "addition_pips");
  native_input.synthetic_spread =
      bool_value(required(input, "synthetic"), "synthetic") ? 1 : 0;
  native_input.output_capacity_limit = capacity;

  while (true) {
    std::vector<char> json(buffer_size(capacity));
    NkbPersistedSpreadStressOutput output{};
    output.json = json.data();
    output.json_capacity = capacity;
    std::uint64_t output_size{};
    const auto status =
        execute_api(NKB_API_OPERATION_CALCULATE_PERSISTED_SPREAD_STRESS,
                    native_input, output, &output_size);
    if (status == NKB_STATUS_OVERFLOW) {
      const auto required =
          output_size < std::numeric_limits<std::uint64_t>::max()
              ? output_size + 1
              : output_size;
      capacity = grow_buffer(capacity, required);
      native_input.output_capacity_limit = capacity;
      continue;
    }
    if (status != NKB_STATUS_OK) {
      throw_api_error(status, "persisted spread stress");
    }
    // Pertahankan konstruksi asli: std::string(json.data()).
    // Menggunakan (data, output_size) identik untuk JSON tanpa null,
    // tapi dikembalikan ke bentuk asli untuk menjamin wire compatibility.
    return std::string(json.data());
  }
}

// ════════════════════════════════════════════════════════════════════════════
// Operation: persisted Monte Carlo (pair / overall)
// ════════════════════════════════════════════════════════════════════════════

std::string persisted_monte_carlo(const iguana::jvalue &input,
                                  const Database &database, bool overall) {
  const auto run_id = unsigned_value(required(input, "run_id"), "run_id");
  const auto pair_run_id =
      unsigned_value(required(input, "pair_run_id"), "pair_run_id");
  const auto simulation_count =
      unsigned_value(required(input, "simulation_count"), "simulation_count");
  if (simulation_count == 0) {
    throw std::invalid_argument("Monte Carlo simulation count is out of range.");
  }
  const auto trades_per_simulation = unsigned_value(
      required(input, "trades_per_simulation"), "trades_per_simulation");
  const auto method = unsigned_value(required(input, "method"), "method");
  const auto risk_model =
      unsigned_value(required(input, "risk_model"), "risk_model");
  const auto initial_capital =
      number_value(required(input, "initial_capital"), "initial_capital");
  const auto drawdown_threshold = number_value(
      required(input, "drawdown_threshold_percent"),
      "drawdown_threshold_percent");
  const auto random_seed =
      unsigned_value(required(input, "random_seed"), "random_seed");
  if (method > 1 || risk_model > 1 ||
      random_seed > std::numeric_limits<std::uint32_t>::max()) {
    throw std::invalid_argument("Monte Carlo options are out of range.");
  }
  const auto configuration =
      overall ? string_value(required(input, "configuration_json"),
                             "configuration_json")
              : std::string{};
  const auto market_type_name =
      overall ? string_value(required(input, "market_type_name"),
                             "market_type_name")
              : std::string{};

  if (simulation_count > std::vector<NkbMonteCarloResult>{}.max_size()) {
    throw std::length_error(
        "Monte Carlo result count exceeds addressable memory.");
  }
  std::vector<NkbMonteCarloResult> results(
      static_cast<std::size_t>(simulation_count));
  NkbPersistedMonteCarloOutput output{};
  output.results = results.data();
  output.result_capacity = simulation_count;

  std::int32_t status{};
  if (overall) {
    NkbApiPersistedOverallMonteCarloInput native_input{};
    native_input.host = database.host.c_str();
    native_input.username = database.username.c_str();
    native_input.password = database.password.c_str();
    native_input.database = database.database.c_str();
    native_input.configuration_json = configuration.c_str();
    native_input.market_type_name = market_type_name.c_str();
    native_input.port = database.port;
    native_input.run_id = run_id;
    native_input.pair_run_id = 0;
    native_input.simulation_count = simulation_count;
    native_input.trades_per_simulation = trades_per_simulation;
    native_input.method = static_cast<std::int32_t>(method);
    native_input.risk_model = static_cast<std::int32_t>(risk_model);
    native_input.initial_capital = initial_capital;
    native_input.drawdown_threshold_percent = drawdown_threshold;
    native_input.random_seed = static_cast<std::uint32_t>(random_seed);
    status = execute_api(
        NKB_API_OPERATION_RUN_PERSISTED_OVERALL_MONTE_CARLO, native_input,
        output);
  } else {
    NkbApiPersistedMonteCarloInput native_input{};
    native_input.host = database.host.c_str();
    native_input.username = database.username.c_str();
    native_input.password = database.password.c_str();
    native_input.database = database.database.c_str();
    native_input.port = database.port;
    native_input.run_id = run_id;
    native_input.pair_run_id = pair_run_id;
    native_input.simulation_count = simulation_count;
    native_input.trades_per_simulation = trades_per_simulation;
    native_input.method = static_cast<std::int32_t>(method);
    native_input.risk_model = static_cast<std::int32_t>(risk_model);
    native_input.initial_capital = initial_capital;
    native_input.drawdown_threshold_percent = drawdown_threshold;
    native_input.random_seed = static_cast<std::uint32_t>(random_seed);
    status = execute_api(
        NKB_API_OPERATION_RUN_PERSISTED_MONTE_CARLO, native_input, output);
  }
  if (status != NKB_STATUS_OK) {
    throw_api_error(status, "persisted Monte Carlo");
  }

  // Named intermediate agar tiap kelompok metrics dapat ditelusuri.
  const auto &summary = output.summary;
  const auto final_equity_metrics =
      "{\"median\":" + number(summary.final_equity_median) +
      ",\"mean\":" + number(summary.final_equity_mean) +
      ",\"p5\":" + number(summary.final_equity_p5) +
      ",\"p25\":" + number(summary.final_equity_p25) +
      ",\"p75\":" + number(summary.final_equity_p75) +
      ",\"p95\":" + number(summary.final_equity_p95) + "}";
  const auto drawdown_percent_metrics =
      "{\"median\":" + number(summary.maximum_drawdown_percent_median) +
      ",\"p95\":" + number(summary.maximum_drawdown_percent_p95) +
      ",\"worst\":" + number(summary.maximum_drawdown_percent_worst) + "}";
  const auto drawdown_amount_metrics =
      "{\"median\":" + number(summary.maximum_drawdown_amount_median) +
      ",\"p95\":" + number(summary.maximum_drawdown_amount_p95) +
      ",\"worst\":" + number(summary.maximum_drawdown_amount_worst) + "}";

  std::string json = "{\"tradesPerSimulation\":" +
                     std::to_string(output.trades_per_simulation) +
                     ",\"equities\":[";
  for (std::size_t index = 0; index < results.size(); ++index) {
    if (index != 0) {
      json.push_back(',');
    }
    json += number(results[index].final_equity);
  }
  json += "],\"drawdowns\":[";
  for (std::size_t index = 0; index < results.size(); ++index) {
    if (index != 0) {
      json.push_back(',');
    }
    json += number(results[index].maximum_drawdown_percent);
  }
  json += "],\"drawdownAmounts\":[";
  for (std::size_t index = 0; index < results.size(); ++index) {
    if (index != 0) {
      json.push_back(',');
    }
    json += number(results[index].maximum_drawdown_amount);
  }
  // Struktur tetap identik: probabilityOfLoss & probabilityOfDrawdown
  // adalah sibling dari finalEquity/maximumDrawdown*, BUKAN dibungkus.
  json += "],\"metrics\":{\"finalEquity\":" + final_equity_metrics +
          ",\"maximumDrawdownPercent\":" + drawdown_percent_metrics +
          ",\"maximumDrawdownAmount\":" + drawdown_amount_metrics +
          ",\"probabilityOfLoss\":" + number(summary.probability_of_loss) +
          ",\"probabilityOfDrawdown\":" +
          number(summary.probability_of_drawdown) +
          "},\"finalEquityHistogram\":[";
  const auto append_histogram = [&json](const auto &histogram) {
    for (std::size_t index = 0; index < std::size(histogram); ++index) {
      if (index != 0) {
        json.push_back(',');
      }
      json += "{\"from\":" + number(histogram[index].from) +
              ",\"to\":" + number(histogram[index].to) +
              ",\"count\":" + std::to_string(histogram[index].count) + "}";
    }
  };
  append_histogram(output.final_equity_histogram);
  json += "],\"maximumDrawdownPercentHistogram\":[";
  append_histogram(output.maximum_drawdown_percent_histogram);
  json += "]}";
  return json;
}

// ════════════════════════════════════════════════════════════════════════════
// Operation: performance_metrics
// ════════════════════════════════════════════════════════════════════════════

std::string performance_metrics(const iguana::jvalue &input) {
  const auto initial_capital =
      number_value(required(input, "initial_capital"), "initial_capital");
  const auto &trades = required(input, "trades");
  const auto &movements = required(input, "movements");
  if (!trades.is_array() || !movements.is_array()) {
    throw std::invalid_argument(
        "Performance metrics trades and movements must be arrays.");
  }
  const auto &trade_values = std::get<iguana::jarray>(trades);
  const auto &movement_values = std::get<iguana::jarray>(movements);
  std::vector<NkbEvaluationMetricsTrade> native_trades;
  native_trades.reserve(trade_values.size());
  for (const auto &trade : trade_values) {
    NkbEvaluationMetricsTrade value{};
    value.profit_loss =
        number_value(required(trade, "profit_loss"), "profit_loss");
    value.has_profit_loss =
        bool_value(required(trade, "has_profit_loss"), "has_profit_loss") ? 1 : 0;
    value.is_closed =
        bool_value(required(trade, "is_closed"), "is_closed") ? 1 : 0;
    value.portfolio_entry_rejected =
        bool_value(required(trade, "portfolio_entry_rejected"),
                   "portfolio_entry_rejected")
            ? 1
            : 0;
    native_trades.push_back(value);
  }
  std::vector<NkbEvaluationMetricsMovement> native_movements;
  native_movements.reserve(movement_values.size());
  for (const auto &movement : movement_values) {
    NkbEvaluationMetricsMovement value{};
    value.timestamp_micros = static_cast<std::int64_t>(
        number_value(required(movement, "timestamp_micros"), "timestamp_micros"));
    value.order_index =
        unsigned_value(required(movement, "order_index"), "order_index");
    value.fill_index =
        unsigned_value(required(movement, "fill_index"), "fill_index");
    value.capital_after =
        number_value(required(movement, "capital_after"), "capital_after");
    value.portfolio_entry_rejected =
        bool_value(required(movement, "portfolio_entry_rejected"),
                   "portfolio_entry_rejected")
            ? 1
            : 0;
    native_movements.push_back(value);
  }
  NkbEvaluationMetricsInput native_input{};
  native_input.trades = native_trades.data();
  native_input.trade_count = native_trades.size();
  native_input.movements = native_movements.data();
  native_input.movement_count = native_movements.size();
  native_input.initial_capital = initial_capital;
  NkbEvaluationMetricsOutput output{};
  const auto status = execute_api(
      NKB_API_OPERATION_CALCULATE_EVALUATION_METRICS, native_input, output);
  if (status != NKB_STATUS_OK) {
    throw_api_error(status, "performance metrics");
  }
  return "{\"hasProfitFactor\":" +
         std::string(output.has_profit_factor == 1 ? "true" : "false") +
         ",\"profitFactor\":" + number(output.profit_factor) +
         ",\"closedTradeCount\":" +
         std::to_string(output.closed_trade_count) +
         ",\"averageDrawdownPercent\":" +
         number(output.average_drawdown_percent) +
         ",\"maximumDrawdownPercent\":" +
         number(output.maximum_drawdown_percent) +
         ",\"medianDrawdownPercent\":" +
         number(output.median_drawdown_percent) + "}";
}

// ════════════════════════════════════════════════════════════════════════════
// Operation: monte_carlo  (in-memory)
// ════════════════════════════════════════════════════════════════════════════

std::string monte_carlo(const iguana::jvalue &input) {
  const auto &trades = required(input, "trades");
  if (!trades.is_array()) {
    throw std::invalid_argument("Monte Carlo trades must be an array.");
  }
  const auto &trade_values = std::get<iguana::jarray>(trades);
  if (trade_values.empty()) {
    throw std::invalid_argument("Monte Carlo requires at least one trade.");
  }
  std::vector<double> profit_loss;
  std::vector<double> capital_at_open;
  profit_loss.reserve(trade_values.size());
  capital_at_open.reserve(trade_values.size());
  for (const auto &trade : trade_values) {
    profit_loss.push_back(
        number_value(required(trade, "profit_loss"), "profit_loss"));
    const auto &capital = required(trade, "capital_at_open");
    if (capital.is_null()) {
      capital_at_open.push_back(std::numeric_limits<double>::quiet_NaN());
    } else {
      capital_at_open.push_back(number_value(capital, "capital_at_open"));
    }
  }
  const auto simulation_count =
      unsigned_value(required(input, "simulation_count"), "simulation_count");
  const auto trades_per_simulation = unsigned_value(
      required(input, "trades_per_simulation"), "trades_per_simulation");
  const auto method = unsigned_value(required(input, "method"), "method");
  const auto risk_model =
      unsigned_value(required(input, "risk_model"), "risk_model");
  const auto initial_capital =
      number_value(required(input, "initial_capital"), "initial_capital");
  const auto random_seed =
      unsigned_value(required(input, "random_seed"), "random_seed");
  if (simulation_count == 0 || method > 1 ||
      risk_model > 1 || random_seed > std::numeric_limits<std::uint32_t>::max()) {
    throw std::invalid_argument("Monte Carlo options are out of range.");
  }

  if (simulation_count > std::vector<NkbMonteCarloResult>{}.max_size()) {
    throw std::length_error(
        "Monte Carlo result count exceeds addressable memory.");
  }
  std::vector<NkbMonteCarloResult> results(
      static_cast<std::size_t>(simulation_count));
  NkbApiMonteCarloInput native_input{};
  native_input.profit_loss = profit_loss.data();
  native_input.capital_at_open = capital_at_open.data();
  native_input.trade_count = trade_values.size();
  native_input.simulation_count = simulation_count;
  native_input.trades_per_simulation = trades_per_simulation;
  native_input.method = static_cast<std::int32_t>(method);
  native_input.risk_model = static_cast<std::int32_t>(risk_model);
  native_input.initial_capital = initial_capital;
  native_input.random_seed = static_cast<std::uint32_t>(random_seed);
  NkbApiMonteCarloOutput native_output{};
  native_output.results = results.data();
  native_output.result_capacity = simulation_count;
  const auto status = execute_api(NKB_API_OPERATION_RUN, native_input, native_output);
  if (status != NKB_STATUS_OK) {
    throw_api_error(status, "Monte Carlo");
  }
  std::string json{"{\"equities\":["};
  for (std::size_t index = 0; index < results.size(); ++index) {
    if (index != 0) {
      json.push_back(',');
    }
    json += number(results[index].final_equity);
  }
  json += "],\"drawdowns\":[";
  for (std::size_t index = 0; index < results.size(); ++index) {
    if (index != 0) {
      json.push_back(',');
    }
    json += number(results[index].maximum_drawdown_percent);
  }
  json += "],\"drawdownAmounts\":[";
  for (std::size_t index = 0; index < results.size(); ++index) {
    if (index != 0) {
      json.push_back(',');
    }
    json += number(results[index].maximum_drawdown_amount);
  }
  return json + "]}";
}

// ════════════════════════════════════════════════════════════════════════════
// Dispatch
// ════════════════════════════════════════════════════════════════════════════

EvaluationApiResult dispatch_operation(const std::string &operation,
                                       const iguana::jvalue &input,
                                       const iguana::jvalue &root) {
  if (operation == "performance_metrics") {
    return {NKB_STATUS_OK, "ok", {}, performance_metrics(input)};
  }
  if (operation == "monte_carlo") {
    return {NKB_STATUS_OK, "ok", {}, monte_carlo(input)};
  }
  if (operation == "session_evaluation_page") {
    return {NKB_STATUS_OK, "ok", {}, session_evaluation_page(input)};
  }
  if (operation == "session_stress") {
    return {NKB_STATUS_OK, "ok", {}, session_stress(input)};
  }
  if (operation == "session_spread_stress") {
    return {NKB_STATUS_OK, "ok", {}, session_spread_stress(input)};
  }

  const Database database(root);
  if (operation == "evaluation_page") {
    return {NKB_STATUS_OK, "ok", {}, evaluation_page(input, database)};
  }
  if (operation == "persisted_stress") {
    return {NKB_STATUS_OK, "ok", {}, persisted_stress(input, database)};
  }
  if (operation == "persisted_spread_stress") {
    return {NKB_STATUS_OK, "ok",
            {}, persisted_spread_stress(input, database)};
  }
  if (operation == "persisted_pair_monte_carlo") {
    return {NKB_STATUS_OK, "ok",
            {}, persisted_monte_carlo(input, database, false)};
  }
  if (operation == "persisted_overall_monte_carlo") {
    return {NKB_STATUS_OK, "ok",
            {}, persisted_monte_carlo(input, database, true)};
  }
  return {NKB_STATUS_UNSUPPORTED_VALUE, "unsupported_operation",
          "The native engine does not support evaluation operation: " +
              operation,
          {}};
}

} // namespace

// ════════════════════════════════════════════════════════════════════════════
// Entry point
// ════════════════════════════════════════════════════════════════════════════

EvaluationApiResult run_evaluation_api(const iguana::jvalue &root) {
  try {
    // ── Phase 1: VALIDATE ──
    const auto operation =
        string_value(required(root, "operation"), "operation");
    const auto &input = required(root, "input");

    // ── Phase 2: DISPATCH ──
    return dispatch_operation(operation, input, root);
  } catch (const ApiFailure &exception) {
    return {exception.status, status_code(exception.status), exception.what(),
            {}};
  } catch (const std::bad_alloc &) {
    return {NKB_STATUS_INTERNAL_ERROR, "resource_exhausted",
            "Native evaluation could not allocate the required resources.", {}};
  } catch (const std::exception &exception) {
    return {NKB_STATUS_INVALID_ARGUMENT, "invalid_configuration",
            exception.what(), {}};
  }
}

} // namespace nikaido::engine