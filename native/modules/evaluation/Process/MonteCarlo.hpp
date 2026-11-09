#ifndef NIKAIDO_EVALUATION_MONTE_CARLO_HPP
#define NIKAIDO_EVALUATION_MONTE_CARLO_HPP

#include "nikaido_native.h"

#include <cstdint>

namespace nikaido::evaluation {

std::int32_t
monte_carlo(const double *profit_loss, const double *capital_at_open,
            std::uint64_t trade_count, std::uint64_t simulation_count,
            std::uint64_t trades_per_simulation, std::int32_t method,
            std::int32_t risk_model, double initial_capital,
            std::uint32_t random_seed, NkbMonteCarloResult *output);

} // namespace nikaido::evaluation

#endif
