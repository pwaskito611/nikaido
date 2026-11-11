#include "CalculatePerformanceMetricsAction.hpp"

#include "modules/evaluation/Process/PerformanceMetrics.hpp"

namespace nikaido::evaluation {

std::int32_t calculate_performance_metrics_action(const NkbApiRequest &request,
                                                  NkbApiResponse &response) {
  if (request.input_size != sizeof(NkbApiEvaluationMetricsInput) ||
      response.output_capacity < sizeof(NkbApiEvaluationMetricsOutput) ||
      request.input == nullptr || response.output == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto &input =
      *static_cast<const NkbApiEvaluationMetricsInput *>(request.input);
  auto &output = *static_cast<NkbApiEvaluationMetricsOutput *>(response.output);
  const auto status = calculate_performance_metrics(input, output);
  if (status == NKB_STATUS_OK) {
    response.output_size = sizeof(output);
  }
  return status;
}

} // namespace nikaido::evaluation
