#include "LoadPersistedEvaluationPageAction.hpp"

#include "modules/evaluation/Process/OverallEvaluation.hpp"
#include "modules/evaluation/Process/PersistedEvaluationPage.hpp"
#include "modules/evaluation/Repository/EvaluationResultRepository.hpp"
#include "ormpp/mysql.hpp"

#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace nikaido::evaluation {

std::int32_t load_persisted_evaluation_page_action(const NkbApiRequest &request,
                                                   NkbApiResponse &response) {
  if (request.input_size != sizeof(NkbApiPersistedEvaluationPageInput) ||
      response.output_capacity < sizeof(NkbApiPersistedEvaluationPageOutput) ||
      request.input == nullptr || response.output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto &input =
      *static_cast<const NkbApiPersistedEvaluationPageInput *>(request.input);
  auto &output =
      *static_cast<NkbApiPersistedEvaluationPageOutput *>(response.output);
  if (input.host == nullptr || input.username == nullptr ||
      input.password == nullptr || input.database == nullptr ||
      input.run_id == 0 || input.port == 0 || input.port > 65535 ||
      input.page == 0 || input.page_size == 0 || input.page_size > 50 ||
      input.cluster_count > 10 ||
      (input.cluster_count != 0 &&
       (input.selected_cluster == 0 ||
        input.selected_cluster > input.cluster_count)) ||
      (input.pair_run_id == 0 && (input.configuration_json == nullptr ||
                                  input.market_type_name == nullptr)) ||
      output.json == nullptr || output.json_capacity == 0) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  ormpp::dbng<ormpp::mysql> database;
  if (!database.connect(input.host, input.username, input.password,
                        input.database, 5, static_cast<int>(input.port))) {
    throw std::runtime_error("Native evaluation database connection failed: " +
                             database.get_last_error());
  }
  constexpr auto overall_json_limit = 16U * 1024U * 1024U;
  const auto maximum_json_bytes =
      input.pair_run_id == 0
          ? overall_json_limit
          : std::numeric_limits<std::size_t>::max();
  const repository::EvaluationResultRepository result_repository(
      database, maximum_json_bytes);
  std::string persisted_results;
  try {
    persisted_results = result_repository.load(
        input.run_id, input.pair_run_id, input.pair_run_id != 0);
  } catch (const repository::NoEvaluationResults &) {
    return NKB_STATUS_NO_EVALUATION_RESULTS;
  } catch (const repository::EvaluationResultWorkloadLimitExceeded &) {
    return NKB_STATUS_EVALUATION_WORKLOAD_LIMIT_EXCEEDED;
  }
  std::string json;
  if (input.pair_run_id != 0) {
    json = build_persisted_evaluation_page(persisted_results, input.page,
                                           input.page_size, input.cluster_count,
                                           input.selected_cluster);
  } else {
    auto evaluation = combine_persisted_overall_evaluation_value(
        std::move(persisted_results), input.configuration_json,
        input.market_type_name, false);
    json = build_persisted_evaluation_page_from_value(
        std::move(evaluation), input.page, input.page_size, input.cluster_count,
        input.selected_cluster);
  }
  response.output_size = static_cast<std::uint64_t>(json.size());
  if (output.json_capacity <= response.output_size) {
    return NKB_STATUS_OVERFLOW;
  }
  std::memcpy(output.json, json.data(), json.size());
  output.json[json.size()] = '\0';
  return NKB_STATUS_OK;
}

} // namespace nikaido::evaluation
