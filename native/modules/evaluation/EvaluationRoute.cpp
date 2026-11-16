// native/modules/evaluation/EvaluationRoute.cpp
#include "EvaluationRoute.hpp"

#include "kernel/RequestInputParser.hpp"
#include "kernel/ResponseEmitter.hpp"
#include "modules/evaluation/action/RunMonteCarloAction.hpp"
#include "modules/evaluation/action/RunPerformanceMetricsAction.hpp"
#include "modules/evaluation/action/RunPersistedEvaluationPageAction.hpp"
#include "modules/evaluation/action/RunPersistedOverallMonteCarloAction.hpp"
#include "modules/evaluation/action/RunPersistedPairMonteCarloAction.hpp"
#include "modules/evaluation/action/RunPersistedSpreadStressAction.hpp"
#include "modules/evaluation/action/RunPersistedStressAction.hpp"
#include "modules/evaluation/action/RunSessionEvaluationPageAction.hpp"
#include "modules/evaluation/action/RunSessionSpreadStressAction.hpp"
#include "modules/evaluation/action/RunSessionStressAction.hpp"

#include <string>

namespace nikaido::evaluation {
namespace {

using nikaido::kernel::required;
using nikaido::kernel::string_value;

struct RouteRequest {
  std::string operation;
  const iguana::jvalue &input;
};

std::expected<RouteRequest, int> parse_route_request(
    const iguana::jvalue &root, std::string_view execution_key) {
  const auto operation = string_value(required(root, "operation"), "operation");
  const auto &input = required(root, "input");
  return RouteRequest{operation, input};
}

int dispatch(const RouteRequest &request, const iguana::jvalue &root,
             std::string_view execution_key) {
  if (request.operation == "performance_metrics") {
    return run_performance_metrics_action(request.input, execution_key);
  }
  if (request.operation == "monte_carlo") {
    return run_monte_carlo_action(request.input, execution_key);
  }
  if (request.operation == "session_evaluation_page") {
    return run_session_evaluation_page_action(request.input, execution_key);
  }
  if (request.operation == "session_stress") {
    return run_session_stress_action(request.input, execution_key);
  }
  if (request.operation == "session_spread_stress") {
    return run_session_spread_stress_action(request.input, execution_key);
  }
  if (request.operation == "evaluation_page") {
    return run_persisted_evaluation_page_action(request.input, root,
                                                execution_key);
  }
  if (request.operation == "persisted_stress") {
    return run_persisted_stress_action(request.input, root, execution_key);
  }
  if (request.operation == "persisted_spread_stress") {
    return run_persisted_spread_stress_action(request.input, root,
                                              execution_key);
  }
  if (request.operation == "persisted_pair_monte_carlo") {
    return run_persisted_pair_monte_carlo_action(request.input, root,
                                                 execution_key);
  }
  if (request.operation == "persisted_overall_monte_carlo") {
    return run_persisted_overall_monte_carlo_action(request.input, root,
                                                    execution_key);
  }
  return nikaido::kernel::emit_failure(
      execution_key, "unsupported_operation",
      "The native engine does not support evaluation operation: " +
          request.operation,
      1);
}

} // namespace

int route(std::string_view execution_key, const iguana::jvalue &root) {
  auto request = parse_route_request(root, execution_key);
  if (!request) {
    return request.error();
  }
  return dispatch(*request, root, execution_key);
}

} // namespace nikaido::evaluation