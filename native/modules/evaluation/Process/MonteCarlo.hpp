#ifndef NIKAIDO_EVALUATION_MONTE_CARLO_HPP
#define NIKAIDO_EVALUATION_MONTE_CARLO_HPP

#include "nikaido_native.h"

#include <cstdint>
#include <string_view>

namespace nikaido::evaluation {

std::int32_t
monte_carlo(const double *profit_loss, const double *capital_at_open,
            std::uint64_t trade_count, std::uint64_t simulation_count,
            std::uint64_t trades_per_simulation, std::int32_t method,
            std::int32_t risk_model, double initial_capital,
            std::uint32_t random_seed, NkbMonteCarloResult *output);

std::int32_t monte_carlo_from_persisted_result(
    std::string_view result_json, std::uint64_t simulation_count,
    std::uint64_t requested_trades_per_simulation,
    std::uint64_t &actual_trades_per_simulation, std::int32_t method,
    std::int32_t risk_model, double initial_capital,
    double drawdown_threshold_percent, std::uint32_t random_seed,
    NkbMonteCarloResult *output, NkbMonteCarloSummary &summary,
    NkbMonteCarloHistogramBin *final_equity_histogram,
    NkbMonteCarloHistogramBin *maximum_drawdown_percent_histogram);

std::int32_t monte_carlo_from_persisted_overall_result(
    std::string_view persisted_results_json,
    std::string_view configuration_json, std::string_view market_type_name,
    std::uint64_t simulation_count,
    std::uint64_t requested_trades_per_simulation,
    std::uint64_t &actual_trades_per_simulation, std::int32_t method,
    std::int32_t risk_model, double initial_capital,
    double drawdown_threshold_percent, std::uint32_t random_seed,
    NkbMonteCarloResult *output, NkbMonteCarloSummary &summary,
    NkbMonteCarloHistogramBin *final_equity_histogram,
    NkbMonteCarloHistogramBin *maximum_drawdown_percent_histogram);

} // namespace nikaido::evaluation

#endif
