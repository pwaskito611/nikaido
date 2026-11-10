#include "RandomSlippage.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace nikaido::backtest {
namespace {

constexpr double random_resolution = 9'007'199'254'740'991.0;

} // namespace

std::expected<double, RandomSlippageError> sample_random_slippage(
    const NkbBacktestRandomSlippageInput &input) noexcept {
  if ((input.distribution != 0 && input.distribution != 1) ||
      !std::isfinite(input.minimum_slippage) || input.minimum_slippage < 0.0 ||
      !std::isfinite(input.maximum_slippage) ||
      input.maximum_slippage < input.minimum_slippage ||
      !std::isfinite(input.mean) ||
      (input.distribution == 1 &&
       (input.mean < input.minimum_slippage ||
        input.mean > input.maximum_slippage)) ||
      !std::isfinite(input.standard_deviation) ||
      input.standard_deviation < 0.0 ||
      !std::isfinite(input.uniform_first) || input.uniform_first < 0.0 ||
      input.uniform_first > 1.0 || !std::isfinite(input.uniform_second) ||
      input.uniform_second < 0.0 || input.uniform_second > 1.0) {
    return std::unexpected(RandomSlippageError::invalid_input);
  }

  if (input.distribution == 0) {
    return input.minimum_slippage +
           input.uniform_first *
               (input.maximum_slippage - input.minimum_slippage);
  }
  if (input.standard_deviation == 0.0) {
    return input.mean;
  }

  const auto first =
      std::max(input.uniform_first, 1.0 / random_resolution);
  const auto standard_normal =
      std::sqrt(-2.0 * std::log(first)) *
      std::cos(2.0 * std::numbers::pi * input.uniform_second);
  const auto sample = input.mean + input.standard_deviation * standard_normal;
  if (!std::isfinite(sample)) {
    return std::unexpected(RandomSlippageError::overflow);
  }

  return std::min(input.maximum_slippage,
                  std::max(input.minimum_slippage, sample));
}

} // namespace nikaido::backtest