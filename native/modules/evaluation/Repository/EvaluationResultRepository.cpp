#include "EvaluationResultRepository.hpp"

#include <ormpp/mysql.hpp>
#ifdef NIKAIDO_ENABLE_SQLITE_REPOSITORY_TESTS
#include <ormpp/sqlite.hpp>
#endif

#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace nikaido::evaluation::repository {
namespace {

struct PairRunReference {
  std::uint64_t id{};
  std::string pair_name;
  std::uint64_t result_size{};
};
YLT_REFL(PairRunReference, id, pair_name, result_size);

std::string json_string(std::string_view value) {
  constexpr std::string_view hex = "0123456789abcdef";
  std::string escaped;
  escaped.reserve(value.size() + 2);
  escaped.push_back('"');
  for (const auto raw_character : value) {
    const auto character = static_cast<unsigned char>(raw_character);
    switch (character) {
    case '"':
      escaped += "\\\"";
      break;
    case '\\':
      escaped += "\\\\";
      break;
    case '\b':
      escaped += "\\b";
      break;
    case '\f':
      escaped += "\\f";
      break;
    case '\n':
      escaped += "\\n";
      break;
    case '\r':
      escaped += "\\r";
      break;
    case '\t':
      escaped += "\\t";
      break;
    default:
      if (character < 0x20) {
        escaped += "\\u00";
        escaped.push_back(hex[character >> 4]);
        escaped.push_back(hex[character & 0x0f]);
      } else {
        escaped.push_back(static_cast<char>(character));
      }
    }
  }
  escaped.push_back('"');
  return escaped;
}

template <typename Database>
void throw_on_error(ormpp::dbng<Database> &database,
                    std::string_view operation) {
  if (database.has_error()) {
    throw std::runtime_error("Native evaluation query failed while " +
                             std::string(operation) + ": " +
                             database.get_last_error());
  }
}

template <typename Database>
std::string result_expression(bool include_decisions) {
  if (include_decisions) {
    return "pair_run.result";
  }
  if constexpr (std::is_same_v<Database, ormpp::mysql>) {
    return "JSON_REMOVE(pair_run.result, '$.results')";
  }
  return "json_remove(pair_run.result, '$.results')";
}

template <typename Database>
std::vector<PairResult> query_pair_result(ormpp::dbng<Database> &database,
                                          std::uint64_t run_id,
                                          std::uint64_t pair_run_id,
                                          bool include_decisions) {
  const auto query =
                             std::string("SELECT pair_run.id AS id, pair_run.pair_name AS pair_name, ") +
                             result_expression<Database>(include_decisions) +
                             " AS result FROM market_type_backtest_pair_run AS pair_run "
      "INNER JOIN market_type_backtest_run AS backtest_run "
      "ON backtest_run.id = pair_run.run_id "
      "WHERE pair_run.run_id = ? "
      "AND backtest_run.status IN ('completed', 'completed_with_failures') "
      "AND pair_run.status = 'succeeded' "
      "AND pair_run.id = ? ORDER BY pair_run.id";
  return database.template query_s<PairResult>(query, run_id, pair_run_id);
}

template <typename Database>
std::vector<PairRunReference> query_pair_reference_batch(
    ormpp::dbng<Database> &database, std::uint64_t run_id,
    std::uint64_t after_id, bool include_decisions) {
  const auto index_hint = [] {
    if constexpr (std::is_same_v<Database, ormpp::mysql>) {
      return " FORCE INDEX (market_type_backtest_pair_run_run_id_id_index)";
    }
    return "";
  }();
    const auto result_column = result_expression<Database>(include_decisions);
  const auto result_size_expression = [] {
    if constexpr (std::is_same_v<Database, ormpp::mysql>) {
      return "OCTET_LENGTH(";
    }
    return "LENGTH(CAST(";
  }();
  const auto result_size_suffix = [] {
    if constexpr (std::is_same_v<Database, ormpp::mysql>) {
      return ")";
    }
    return " AS BLOB))";
  }();
  const auto query =
      std::string("SELECT pair_run.id AS id, pair_run.pair_name AS pair_name, ") +
      result_size_expression + result_column + result_size_suffix +
      " AS result_size " +
      "FROM market_type_backtest_pair_run AS pair_run" + index_hint +
      " "
      "INNER JOIN market_type_backtest_run AS backtest_run "
      "ON backtest_run.id = pair_run.run_id "
      "WHERE pair_run.run_id = ? "
      "AND backtest_run.status IN ('completed', 'completed_with_failures') "
      "AND pair_run.status = 'succeeded' "
      "AND pair_run.id > ? ORDER BY pair_run.id LIMIT 16";
  return database.template query_s<PairRunReference>(query, run_id, after_id);
}

void append_pair_result(std::string &json, const PairResult &record,
                        bool &first) {
  if (record.id == 0 || record.pair_name.empty() || record.result.empty()) {
    throw std::runtime_error(
        "A successful persisted pair result has incomplete evaluation data.");
  }
  if (!first) {
    json.push_back(',');
  }
  first = false;
  json += "{\"id\":" + std::to_string(record.id) +
          ",\"pair_name\":" + json_string(record.pair_name) +
          ",\"result\":" + record.result + "}";
}

void ensure_size_within_limit(std::size_t current_size,
                              std::uint64_t result_size,
                              std::size_t metadata_size,
                              std::size_t maximum_size) {
  if (current_size > maximum_size ||
      result_size > maximum_size - current_size ||
      metadata_size > maximum_size - current_size -
                          static_cast<std::size_t>(result_size)) {
    throw EvaluationResultWorkloadLimitExceeded(
      "Persisted evaluation results exceed the configured size limit.");
  }
}

} // namespace

template <typename Database>
EvaluationResultRepository<Database>::EvaluationResultRepository(
  ormpp::dbng<Database> &database, std::size_t maximum_json_bytes)
  : database_(database), maximum_json_bytes_(maximum_json_bytes) {}

template <typename Database>
std::string
EvaluationResultRepository<Database>::load(std::uint64_t run_id,
                                           std::uint64_t pair_run_id,
                                           bool include_decisions) const {
  if (run_id == 0) {
    throw std::invalid_argument(
        "Evaluation requires a positive backtest run ID.");
  }
  std::string json = "{\"pair_runs\":[";
  constexpr auto reserved_closing_bytes = std::size_t{2};
  if (json.size() > maximum_json_bytes_ ||
      reserved_closing_bytes > maximum_json_bytes_ - json.size()) {
    throw EvaluationResultWorkloadLimitExceeded(
      "Persisted evaluation results exceed the configured size limit.");
  }
  std::size_t estimated_json_size = json.size() + reserved_closing_bytes;
  bool first = true;
  std::size_t loaded_count = 0;
  if (pair_run_id != 0) {
    const auto records = query_pair_result(database_, run_id, pair_run_id,
                                           include_decisions);
    throw_on_error(database_, "loading persisted pair results");
    for (const auto &record : records) {
      const auto metadata_size = json_string(record.pair_name).size() +
                                 std::to_string(record.id).size() + 64;
      ensure_size_within_limit(estimated_json_size, record.result.size(),
                               metadata_size, maximum_json_bytes_);
      estimated_json_size += record.result.size() + metadata_size;
      append_pair_result(json, record, first);
      ++loaded_count;
    }
  } else {
    std::uint64_t after_id = 0;
    while (true) {
      const auto references = query_pair_reference_batch(
          database_, run_id, after_id, include_decisions);
      throw_on_error(database_, "loading persisted pair-result batches");
      if (references.empty()) {
        break;
      }
      for (const auto &reference : references) {
        if (reference.id <= after_id) {
          throw std::runtime_error(
              "Persisted pair results are not ordered by ID.");
        }
        const auto metadata_size = json_string(reference.pair_name).size() +
                                   std::to_string(reference.id).size() + 64;
        ensure_size_within_limit(estimated_json_size, reference.result_size,
                                 metadata_size, maximum_json_bytes_);
        estimated_json_size +=
            static_cast<std::size_t>(reference.result_size) + metadata_size;
        const auto records = query_pair_result(
            database_, run_id, reference.id, include_decisions);
        throw_on_error(database_, "loading a persisted pair result");
        if (records.size() != 1) {
          throw std::runtime_error(
              "A successful persisted pair result changed while being loaded.");
        }
        append_pair_result(json, records.front(), first);
        after_id = reference.id;
        ++loaded_count;
      }
    }
  }
  if (loaded_count == 0) {
    throw NoEvaluationResults(
        "No successful pair results were found for the requested backtest.");
  }
  json += "]}";
  if (json.size() > maximum_json_bytes_) {
    throw EvaluationResultWorkloadLimitExceeded(
      "Persisted evaluation results exceed the configured size limit.");
  }

  return json;
}

template class EvaluationResultRepository<ormpp::mysql>;
#ifdef NIKAIDO_ENABLE_SQLITE_REPOSITORY_TESTS
template class EvaluationResultRepository<ormpp::sqlite>;
#endif

} // namespace nikaido::evaluation::repository
