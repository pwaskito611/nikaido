#include "RunPersistedOverallMonteCarloAction.hpp"

#include "modules/evaluation/Process/MonteCarlo.hpp"
#include "modules/evaluation/Repository/EvaluationResultRepository.hpp"
#include "ormpp/mysql.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace nikaido::evaluation {

std::int32_t
run_persisted_overall_monte_carlo_action(const NkbApiRequest &request,
                                         NkbApiResponse &response) {
  if (request.input_size != sizeof(NkbApiPersistedOverallMonteCarloInput) ||
      response.output_capacity < sizeof(NkbApiPersistedMonteCarloOutput) ||
      request.input == nullptr || response.output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto &input =
      *static_cast<const NkbApiPersistedOverallMonteCarloInput *>(
          request.input);
  auto &output =
      *static_cast<NkbApiPersistedMonteCarloOutput *>(response.output);
  if (input.host == nullptr || input.username == nullptr ||
      input.password == nullptr || input.database == nullptr ||
      input.configuration_json == nullptr ||
      input.market_type_name == nullptr || input.run_id == 0 ||
      input.pair_run_id != 0 || input.port == 0 || input.port > 65535 ||
      input.simulation_count == 0 || input.simulation_count > 10'000 ||
      output.results == nullptr ||
      output.result_capacity < input.simulation_count ||
      !std::isfinite(input.drawdown_threshold_percent) ||
      input.drawdown_threshold_percent < 0.0 ||
      input.drawdown_threshold_percent > 100.0) {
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

  const auto status = monte_carlo_from_persisted_overall_result(
      json, input.configuration_json, input.market_type_name,
      input.simulation_count, input.trades_per_simulation,
      output.trades_per_simulation, input.method, input.risk_model,
      input.initial_capital, input.drawdown_threshold_percent,
      input.random_seed, output.results, output.summary,
      output.final_equity_histogram, output.maximum_drawdown_percent_histogram);
  if (status == NKB_STATUS_OK) {
    response.output_size = sizeof(output);
  }
  return status;
}

} // namespace nikaido::evaluation
