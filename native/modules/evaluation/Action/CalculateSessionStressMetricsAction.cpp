#include "CalculateSessionStressMetricsAction.hpp"

#include "modules/evaluation/Process/FluctuationStressMetrics.hpp"

#include <cmath>
#include <string>

namespace nikaido::evaluation {

std::int32_t
calculate_session_stress_metrics_action(const NkbApiRequest &request,
                                        NkbApiResponse &response) {
  if (request.input == nullptr ||
      request.input_size != sizeof(NkbApiSessionStressMetricsInput) ||
      response.output == nullptr ||
      response.output_capacity < sizeof(NkbApiSessionStressMetricsOutput)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto &input =
      *static_cast<const NkbApiSessionStressMetricsInput *>(request.input);
  auto &output =
      *static_cast<NkbApiSessionStressMetricsOutput *>(response.output);
  if (input.result_json == nullptr || *input.result_json == '\0' ||
      !std::isfinite(input.stress_parameter) || input.stress_parameter < 0.0) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto envelope =
      "{\"pair_runs\":[{\"result\":" + std::string(input.result_json) + "}]}";
  return calculate_persisted_fluctuation_stress_metrics(
      envelope, input.stress_parameter, output);
}

} // namespace nikaido::evaluation
