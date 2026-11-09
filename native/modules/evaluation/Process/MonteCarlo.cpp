#include "MonteCarlo.hpp"

#include "nikaido_native.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <random>
#include <vector>

namespace nikaido::evaluation {
namespace {

constexpr std::uint64_t max_items = 100'000'000;

bool finite(double value) noexcept { return std::isfinite(value); }

std::uint64_t bounded_random(std::mt19937 &engine,
                             std::uint64_t bound) noexcept {
  const auto threshold = static_cast<std::uint64_t>(-bound) % bound;
  for (;;) {
    const auto value = (static_cast<std::uint64_t>(engine()) << 32) | engine();
    if (value >= threshold) {
      return value % bound;
    }
  }
}

} // namespace

std::int32_t
monte_carlo(const double *profit_loss, const double *capital_at_open,
            std::uint64_t trade_count, std::uint64_t simulation_count,
            std::uint64_t trades_per_simulation, std::int32_t method,
            std::int32_t risk_model, double initial_capital,
            std::uint32_t random_seed, NkbMonteCarloResult *output) {
  if (profit_loss == nullptr || output == nullptr || trade_count == 0 ||
      trade_count > max_items || simulation_count == 0 ||
      simulation_count > max_items || trades_per_simulation == 0 ||
      trades_per_simulation > max_items ||
      simulation_count > max_items / trades_per_simulation ||
      !finite(initial_capital) || initial_capital <= 0.0 ||
      (method != NKB_MONTE_CARLO_SHUFFLE &&
       method != NKB_MONTE_CARLO_BOOTSTRAP) ||
      (risk_model != NKB_MONTE_CARLO_FIXED_PL &&
       risk_model != NKB_MONTE_CARLO_COMPOUNDED_RETURN) ||
      (method == NKB_MONTE_CARLO_SHUFFLE &&
       trades_per_simulation != trade_count) ||
      (risk_model == NKB_MONTE_CARLO_COMPOUNDED_RETURN &&
       capital_at_open == nullptr)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  for (std::uint64_t index = 0; index < trade_count; ++index) {
    if (!finite(profit_loss[index]) ||
        (risk_model == NKB_MONTE_CARLO_COMPOUNDED_RETURN &&
         (!finite(capital_at_open[index]) || capital_at_open[index] <= 0.0))) {
      return NKB_STATUS_INVALID_VALUE;
    }
  }

  std::mt19937 engine(random_seed);
  std::vector<std::uint64_t> indices(static_cast<std::size_t>(trade_count));
  std::iota(indices.begin(), indices.end(), std::uint64_t{0});
  for (std::uint64_t simulation = 0; simulation < simulation_count;
       ++simulation) {
    if (method == NKB_MONTE_CARLO_SHUFFLE) {
      for (std::uint64_t index = trade_count; index > 1; --index) {
        const auto swap_index = bounded_random(engine, index);
        std::swap(indices[static_cast<std::size_t>(index - 1)],
                  indices[static_cast<std::size_t>(swap_index)]);
      }
    }
    auto equity = initial_capital;
    auto peak_equity = initial_capital;
    auto maximum_drawdown_amount = 0.0;
    auto maximum_drawdown_percent = 0.0;
    for (std::uint64_t step = 0; step < trades_per_simulation; ++step) {
      const auto trade_index = method == NKB_MONTE_CARLO_SHUFFLE
                                   ? indices[static_cast<std::size_t>(step)]
                                   : bounded_random(engine, trade_count);
      const auto next_equity =
          risk_model == NKB_MONTE_CARLO_FIXED_PL
              ? equity + profit_loss[trade_index]
              : equity * (1.0 + profit_loss[trade_index] /
                                    capital_at_open[trade_index]);
      if (!finite(next_equity)) {
        return NKB_STATUS_OVERFLOW;
      }
      if (next_equity <= 0.0) {
        equity = 0.0;
        maximum_drawdown_amount =
            std::max(maximum_drawdown_amount, peak_equity);
        maximum_drawdown_percent = 100.0;
        break;
      }
      equity = next_equity;
      peak_equity = std::max(peak_equity, equity);
      const auto drawdown_amount = peak_equity - equity;
      const auto drawdown_percent =
          peak_equity > 0.0 ? drawdown_amount / peak_equity * 100.0 : 100.0;
      maximum_drawdown_amount =
          std::max(maximum_drawdown_amount, drawdown_amount);
      maximum_drawdown_percent =
          std::max(maximum_drawdown_percent, drawdown_percent);
    }
    output[simulation] = {equity, maximum_drawdown_percent,
                          maximum_drawdown_amount};
  }
  return NKB_STATUS_OK;
}

} // namespace nikaido::evaluation
