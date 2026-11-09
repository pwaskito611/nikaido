#include "modules/evaluation/Process/MonteCarlo.hpp"

#include <cassert>
#include <cmath>
#include <limits>

int main() {
  const double profit_loss[]{10.0, -20.0};
  NkbMonteCarloResult results[2]{};

  const auto status = nikaido::evaluation::monte_carlo(
      profit_loss, nullptr, 2, 2, 2, NKB_MONTE_CARLO_SHUFFLE,
      NKB_MONTE_CARLO_FIXED_PL, 100.0, 43, results);
  assert(status == NKB_STATUS_OK);
  assert(results[0].final_equity == 90.0);
  assert(results[0].maximum_drawdown_amount >= 20.0);

  const auto invalid = nikaido::evaluation::monte_carlo(
      profit_loss, nullptr, 2, 2, 1, NKB_MONTE_CARLO_SHUFFLE,
      NKB_MONTE_CARLO_FIXED_PL, 100.0, 43, results);
  assert(invalid == NKB_STATUS_INVALID_ARGUMENT);

  const double non_finite_profit_loss[]{
      std::numeric_limits<double>::quiet_NaN(), -20.0};
  const auto invalid_value = nikaido::evaluation::monte_carlo(
      non_finite_profit_loss, nullptr, 2, 2, 2, NKB_MONTE_CARLO_SHUFFLE,
      NKB_MONTE_CARLO_FIXED_PL, 100.0, 43, results);
  assert(invalid_value == NKB_STATUS_INVALID_VALUE);

  return 0;
}
