#include "CalculatePersistedSpreadStressAction.hpp"

#include "modules/evaluation/Process/OverallEvaluation.hpp"
#include "modules/evaluation/Process/SpreadStress.hpp"
#include "modules/evaluation/Repository/EvaluationResultRepository.hpp"
#include "ormpp/mysql.hpp"

#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

namespace nikaido::evaluation {

std::int32_t
calculate_persisted_spread_stress_action(const NkbApiRequest &request,
                                         NkbApiResponse &response) {
  if (request.input_size != sizeof(NkbApiPersistedSpreadStressInput) ||
      response.output_capacity < sizeof(NkbApiPersistedSpreadStressOutput) ||
      request.input == nullptr || response.output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto &input =
      *static_cast<const NkbApiPersistedSpreadStressInput *>(request.input);
  auto &output =
      *static_cast<NkbApiPersistedSpreadStressOutput *>(response.output);
  if (input.host == nullptr || input.username == nullptr ||
      input.password == nullptr || input.database == nullptr ||
      input.run_id == 0 || input.port == 0 || input.port > 65535 ||
      !std::isfinite(input.addition_pips) || input.addition_pips < 0.0 ||
      (input.synthetic_spread != 0 && input.synthetic_spread != 1) ||
      input.output_capacity_limit == 0 || output.json == nullptr ||
      output.json_capacity == 0 ||
      input.output_capacity_limit != output.json_capacity ||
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
  std::string persisted_results;
  try {
    persisted_results = result_repository.load(input.run_id, input.pair_run_id);
  } catch (const repository::NoEvaluationResults &) {
    return NKB_STATUS_NO_EVALUATION_RESULTS;
  }
  if (input.pair_run_id == 0) {
    persisted_results = combine_persisted_overall_evaluation(
        std::move(persisted_results), input.configuration_json,
        input.market_type_name);
  }

  std::string json;
  const auto status =
      calculate_persisted_spread_stress(persisted_results, input.addition_pips,
                                        input.synthetic_spread != 0, json);
  if (status != NKB_STATUS_OK) {
    return status;
  }
  response.output_size = static_cast<std::uint64_t>(json.size());
  if (output.json_capacity <= response.output_size) {
    response.output_size = 0;
    return NKB_STATUS_EVALUATION_WORKLOAD_LIMIT_EXCEEDED;
  }
  std::memcpy(output.json, json.data(), json.size());
  output.json[json.size()] = '\0';
  return NKB_STATUS_OK;
}

} // namespace nikaido::evaluation
