#include "LoadResultsAction.hpp"

#include "modules/evaluation/Repository/EvaluationResultRepository.hpp"
#include "ormpp/mysql.hpp"

#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

namespace nikaido::evaluation {

std::int32_t load_results_action(const NkbApiRequest &request,
                                 NkbApiResponse &response) {
  if (request.input_size != sizeof(NkbApiEvaluationLoadInput) ||
      response.output_capacity < sizeof(NkbApiEvaluationLoadOutput)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto &input =
      *static_cast<const NkbApiEvaluationLoadInput *>(request.input);
  auto &output = *static_cast<NkbApiEvaluationLoadOutput *>(response.output);
  if (input.host == nullptr || input.username == nullptr ||
      input.password == nullptr || input.database == nullptr ||
      input.run_id == 0 || input.port == 0 || input.port > 65535 ||
      output.json == nullptr || output.json_capacity == 0) {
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

  if (json.size() >= std::numeric_limits<std::uint64_t>::max()) {
    return NKB_STATUS_OVERFLOW;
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
