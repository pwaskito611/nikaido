#include "CalculatePersistedStressMetricsAction.hpp"

#include "modules/evaluation/Process/FluctuationStressMetrics.hpp"
#include "modules/evaluation/Process/OverallEvaluation.hpp"
#include "modules/evaluation/Repository/EvaluationResultRepository.hpp"
#include "ormpp/mysql.hpp"

#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace nikaido::evaluation {

std::int32_t
calculate_persisted_stress_metrics_action(const NkbApiRequest &request,
                                          NkbApiResponse &response) {
  if (request.input_size != sizeof(NkbApiPersistedStressMetricsInput) ||
      response.output_capacity < sizeof(NkbApiPersistedStressMetricsOutput) ||
      request.input == nullptr || response.output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto &input =
      *static_cast<const NkbApiPersistedStressMetricsInput *>(request.input);
  auto &output =
      *static_cast<NkbApiPersistedStressMetricsOutput *>(response.output);
  if (input.host == nullptr || input.username == nullptr ||
      input.password == nullptr || input.database == nullptr ||
      input.run_id == 0 || input.port == 0 || input.port > 65535 ||
      !std::isfinite(input.stress_parameter) || input.stress_parameter < 0.0 ||
      (input.pair_run_id == 0 && (input.configuration_json == nullptr ||
                                  input.market_type_name == nullptr))) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  ormpp::dbng<ormpp::mysql> database;
  if (!database.connect(input.host, input.username, input.password,
                        input.database, 5, static_cast<int>(input.port))) {
    throw std::runtime_error("Native evaluation database connection failed: " +
                             database.get_last_error());
  }
  const repository::EvaluationResultRepository result_repository(database);
  std::string json;
  try {
    json = result_repository.load(
        input.run_id, input.pair_run_id, input.pair_run_id != 0);
  } catch (const repository::NoEvaluationResults &) {
    return NKB_STATUS_NO_EVALUATION_RESULTS;
  }
  if (input.pair_run_id == 0) {
    const auto evaluation = combine_persisted_overall_evaluation_value(
        std::move(json), input.configuration_json, input.market_type_name,
        false, false);
    const auto status = calculate_persisted_fluctuation_stress_metrics_from_value(
        evaluation, input.stress_parameter, output);
    if (status == NKB_STATUS_OK) {
      response.output_size = sizeof(output);
    }
    return status;
  }

  const auto status = calculate_persisted_fluctuation_stress_metrics(
      json, input.stress_parameter, output);
  if (status == NKB_STATUS_OK) {
    response.output_size = sizeof(output);
  }
  return status;
}

} // namespace nikaido::evaluation
