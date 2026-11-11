#include "dispatcher.hpp"

#include "modules/backtest/Action/RunBacktestAction.hpp"
#include "modules/backtest/Action/RunDatabaseBacktestAction.hpp"
#include "modules/evaluation/Action/CalculatePerformanceMetricsAction.hpp"
#include "modules/evaluation/Action/CalculatePersistedPairMetricsAction.hpp"
#include "modules/evaluation/Action/CalculatePersistedSpreadStressAction.hpp"
#include "modules/evaluation/Action/CalculatePersistedStressMetricsAction.hpp"
#include "modules/evaluation/Action/CombinePersistedOverallEvaluationAction.hpp"
#include "modules/evaluation/Action/LoadPersistedEvaluationPageAction.hpp"
#include "modules/evaluation/Action/LoadResultsAction.hpp"
#include "modules/evaluation/Action/RunMonteCarloAction.hpp"
#include "modules/evaluation/Action/RunPersistedMonteCarloAction.hpp"
#include "modules/evaluation/Action/RunPersistedOverallMonteCarloAction.hpp"
#include "modules/evaluation/Action/BuildSessionEvaluationPageAction.hpp"
#include "modules/evaluation/Action/CalculateSessionSpreadStressAction.hpp"
#include "modules/evaluation/Action/CalculateSessionStressMetricsAction.hpp"

namespace nikaido::api {

std::int32_t dispatch(const NkbApiRequest &request, NkbApiResponse &response) {
  if (request.module == NKB_API_MODULE_BACKTEST &&
      request.operation == NKB_API_OPERATION_RUN) {
    return backtest::run_action(request, response);
  }
  if (request.module == NKB_API_MODULE_BACKTEST &&
      request.operation == NKB_API_OPERATION_RUN_DATABASE_BACKTEST) {
    return backtest::run_database_action(request, response);
  }
  if (request.module == NKB_API_MODULE_EVALUATION &&
      request.operation == NKB_API_OPERATION_RUN) {
    return evaluation::run_monte_carlo_action(request, response);
  }
  if (request.module == NKB_API_MODULE_EVALUATION &&
      request.operation == NKB_API_OPERATION_LOAD_EVALUATION_RESULTS) {
    return evaluation::load_results_action(request, response);
  }
  if (request.module == NKB_API_MODULE_EVALUATION &&
      request.operation == NKB_API_OPERATION_CALCULATE_EVALUATION_METRICS) {
    return evaluation::calculate_performance_metrics_action(request, response);
  }
  if (request.module == NKB_API_MODULE_EVALUATION &&
      request.operation == NKB_API_OPERATION_CALCULATE_PERSISTED_PAIR_METRICS) {
    return evaluation::calculate_persisted_pair_metrics_action(request,
                                                               response);
  }
  if (request.module == NKB_API_MODULE_EVALUATION &&
      request.operation == NKB_API_OPERATION_RUN_PERSISTED_MONTE_CARLO) {
    return evaluation::run_persisted_monte_carlo_action(request, response);
  }
  if (request.module == NKB_API_MODULE_EVALUATION &&
      request.operation ==
          NKB_API_OPERATION_RUN_PERSISTED_OVERALL_MONTE_CARLO) {
    return evaluation::run_persisted_overall_monte_carlo_action(request,
                                                                response);
  }
  if (request.module == NKB_API_MODULE_EVALUATION &&
      request.operation ==
          NKB_API_OPERATION_CALCULATE_PERSISTED_STRESS_METRICS) {
    return evaluation::calculate_persisted_stress_metrics_action(request,
                                                                 response);
  }
  if (request.module == NKB_API_MODULE_EVALUATION &&
      request.operation ==
          NKB_API_OPERATION_COMBINE_PERSISTED_OVERALL_EVALUATION) {
    return evaluation::combine_persisted_overall_evaluation_action(request,
                                                                   response);
  }
  if (request.module == NKB_API_MODULE_EVALUATION &&
      request.operation ==
          NKB_API_OPERATION_CALCULATE_PERSISTED_SPREAD_STRESS) {
    return evaluation::calculate_persisted_spread_stress_action(request,
                                                                response);
  }
  if (request.module == NKB_API_MODULE_EVALUATION &&
      request.operation == NKB_API_OPERATION_LOAD_PERSISTED_EVALUATION_PAGE) {
    return evaluation::load_persisted_evaluation_page_action(request, response);
  }
  if (request.module == NKB_API_MODULE_EVALUATION &&
      request.operation == NKB_API_OPERATION_BUILD_SESSION_EVALUATION_PAGE) {
    return evaluation::build_session_evaluation_page_action(request, response);
  }
  if (request.module == NKB_API_MODULE_EVALUATION &&
      request.operation == NKB_API_OPERATION_CALCULATE_SESSION_STRESS_METRICS) {
    return evaluation::calculate_session_stress_metrics_action(request,
                                                               response);
  }
  if (request.module == NKB_API_MODULE_EVALUATION &&
      request.operation == NKB_API_OPERATION_CALCULATE_SESSION_SPREAD_STRESS) {
    return evaluation::calculate_session_spread_stress_action(request,
                                                              response);
  }
  return NKB_STATUS_UNSUPPORTED_VALUE;
}

} // namespace nikaido::api
