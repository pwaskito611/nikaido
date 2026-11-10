#include "dispatcher.hpp"

#include "modules/backtest/Action/BacktestAction.hpp"
#include "modules/evaluation/Action/EvaluationAction.hpp"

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
  return NKB_STATUS_UNSUPPORTED_VALUE;
}

} // namespace nikaido::api
