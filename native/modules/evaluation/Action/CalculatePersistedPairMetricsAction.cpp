#include "CalculatePersistedPairMetricsAction.hpp"

#include "modules/evaluation/Process/PerformanceMetrics.hpp"
#include "modules/evaluation/Repository/EvaluationResultRepository.hpp"
#include "ormpp/mysql.hpp"

#include <stdexcept>
#include <string>

namespace nikaido::evaluation {

std::int32_t
calculate_persisted_pair_metrics_action(const NkbApiRequest &request,
                                        NkbApiResponse &response) {
  if (request.input_size != sizeof(NkbApiEvaluationLoadInput) ||
      response.output_capacity < sizeof(NkbApiEvaluationMetricsOutput) ||
      request.input == nullptr || response.output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto &input =
      *static_cast<const NkbApiEvaluationLoadInput *>(request.input);
  auto &output = *static_cast<NkbApiEvaluationMetricsOutput *>(response.output);
  if (input.host == nullptr || input.username == nullptr ||
      input.password == nullptr || input.database == nullptr ||
      input.run_id == 0 || input.pair_run_id == 0 || input.port == 0 ||
      input.port > 65535) {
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
    json = result_repository.load(input.run_id, input.pair_run_id);
  } catch (const repository::NoEvaluationResults &) {
    return NKB_STATUS_NO_EVALUATION_RESULTS;
  }
  const auto status = calculate_persisted_pair_metrics(json, output);
  if (status == NKB_STATUS_OK) {
    response.output_size = sizeof(output);
  }
  return status;
}

} // namespace nikaido::evaluation
