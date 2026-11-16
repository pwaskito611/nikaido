#include "dispatcher.hpp"

#include "modules/backtest/Action/RunBacktestAction.hpp"
#include "modules/backtest/Action/RunDatabaseBacktestAction.hpp"
#include "modules/evaluation/Action/BuildSessionEvaluationPageAction.hpp"
#include "modules/evaluation/Action/CalculatePerformanceMetricsAction.hpp"
#include "modules/evaluation/Action/CalculatePersistedPairMetricsAction.hpp"
#include "modules/evaluation/Action/CalculatePersistedSpreadStressAction.hpp"
#include "modules/evaluation/Action/CalculatePersistedStressMetricsAction.hpp"
#include "modules/evaluation/Action/CalculateSessionSpreadStressAction.hpp"
#include "modules/evaluation/Action/CalculateSessionStressMetricsAction.hpp"
#include "modules/evaluation/Action/CombinePersistedOverallEvaluationAction.hpp"
#include "modules/evaluation/Action/LoadPersistedEvaluationPageAction.hpp"
#include "modules/evaluation/Action/LoadResultsAction.hpp"
#include "modules/evaluation/Action/RunMonteCarloAction.hpp"
#include "modules/evaluation/Action/RunPersistedMonteCarloAction.hpp"
#include "modules/evaluation/Action/RunPersistedOverallMonteCarloAction.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace nikaido::api {
namespace {

using Handler = std::int32_t (*)(const NkbApiRequest &, NkbApiResponse &);

struct OperationRoute {
  std::uint32_t operation;
  Handler handler;
};

struct ModuleRoute {
  std::uint32_t module;
  std::span<const OperationRoute> operations;
};

// === Route tables ==========================================================

// Operation ids are unique per module, not globally: the same id (for example
// NKB_API_OPERATION_RUN) may route to a different handler in each module.
constexpr auto kBacktestRoutes = std::array{
    OperationRoute{NKB_API_OPERATION_RUN, &backtest::run_action},
    OperationRoute{NKB_API_OPERATION_RUN_DATABASE_BACKTEST,
                   &backtest::run_database_action},
};

constexpr auto kEvaluationRoutes = std::array{
    OperationRoute{NKB_API_OPERATION_RUN, &evaluation::run_monte_carlo_action},
    OperationRoute{NKB_API_OPERATION_LOAD_EVALUATION_RESULTS,
                   &evaluation::load_results_action},
    OperationRoute{NKB_API_OPERATION_CALCULATE_EVALUATION_METRICS,
                   &evaluation::calculate_performance_metrics_action},
    OperationRoute{NKB_API_OPERATION_CALCULATE_PERSISTED_PAIR_METRICS,
                   &evaluation::calculate_persisted_pair_metrics_action},
    OperationRoute{NKB_API_OPERATION_RUN_PERSISTED_MONTE_CARLO,
                   &evaluation::run_persisted_monte_carlo_action},
    OperationRoute{NKB_API_OPERATION_RUN_PERSISTED_OVERALL_MONTE_CARLO,
                   &evaluation::run_persisted_overall_monte_carlo_action},
    OperationRoute{NKB_API_OPERATION_CALCULATE_PERSISTED_STRESS_METRICS,
                   &evaluation::calculate_persisted_stress_metrics_action},
    OperationRoute{NKB_API_OPERATION_COMBINE_PERSISTED_OVERALL_EVALUATION,
                   &evaluation::combine_persisted_overall_evaluation_action},
    OperationRoute{NKB_API_OPERATION_CALCULATE_PERSISTED_SPREAD_STRESS,
                   &evaluation::calculate_persisted_spread_stress_action},
    OperationRoute{NKB_API_OPERATION_LOAD_PERSISTED_EVALUATION_PAGE,
                   &evaluation::load_persisted_evaluation_page_action},
    OperationRoute{NKB_API_OPERATION_BUILD_SESSION_EVALUATION_PAGE,
                   &evaluation::build_session_evaluation_page_action},
    OperationRoute{NKB_API_OPERATION_CALCULATE_SESSION_STRESS_METRICS,
                   &evaluation::calculate_session_stress_metrics_action},
    OperationRoute{NKB_API_OPERATION_CALCULATE_SESSION_SPREAD_STRESS,
                   &evaluation::calculate_session_spread_stress_action},
};

constexpr auto kModuleRoutes = std::array{
    ModuleRoute{NKB_API_MODULE_BACKTEST, kBacktestRoutes},
    ModuleRoute{NKB_API_MODULE_EVALUATION, kEvaluationRoutes},
};

// === Route table validation (compile time) =================================

template <std::size_t N>
constexpr bool has_unique_operations(
    const std::array<OperationRoute, N> &routes) {
  for (std::size_t i = 0; i < N; ++i) {
    for (std::size_t j = i + 1; j < N; ++j) {
      if (routes[i].operation == routes[j].operation) {
        return false;
      }
    }
  }
  return true;
}

template <std::size_t N>
constexpr bool has_unique_modules(const std::array<ModuleRoute, N> &routes) {
  for (std::size_t i = 0; i < N; ++i) {
    for (std::size_t j = i + 1; j < N; ++j) {
      if (routes[i].module == routes[j].module) {
        return false;
      }
    }
  }
  return true;
}

static_assert(has_unique_modules(kModuleRoutes),
              "Duplicate module registered in the module route table.");
static_assert(has_unique_operations(kBacktestRoutes),
              "Duplicate operation registered for the backtest module.");
static_assert(has_unique_operations(kEvaluationRoutes),
              "Duplicate operation registered for the evaluation module.");

// === Route lookup ==========================================================

std::optional<std::span<const OperationRoute>> find_module_operations(
    const std::uint32_t module) {
  for (const auto &module_route : kModuleRoutes) {
    if (module_route.module == module) {
      return module_route.operations;
    }
  }
  return std::nullopt;
}

std::optional<Handler> find_operation_handler(
    const std::span<const OperationRoute> operations,
    const std::uint32_t operation) {
  for (const auto &route : operations) {
    if (route.operation == operation) {
      return route.handler;
    }
  }
  return std::nullopt;
}

} // namespace

// === Entrypoint ============================================================

std::int32_t dispatch(const NkbApiRequest &request, NkbApiResponse &response) {
  // ── Phase 1: RESOLVE MODULE ──
  const auto operations = find_module_operations(request.module);
  if (!operations.has_value()) {
    return NKB_STATUS_UNSUPPORTED_VALUE;
  }

  // ── Phase 2: RESOLVE OPERATION ──
  const auto handler = find_operation_handler(*operations, request.operation);
  if (!handler.has_value()) {
    return NKB_STATUS_UNSUPPORTED_VALUE;
  }

  // ── Phase 3: FORWARD ──
  return (*handler)(request, response);
}

} // namespace nikaido::api