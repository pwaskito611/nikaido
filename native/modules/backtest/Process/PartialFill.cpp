#include "PartialFill.hpp"

#include "nikaido_native.h"

#include <algorithm>
#include <cmath>

namespace nikaido::backtest {

std::int32_t fill_quantity(double requested_quantity, double remaining_quantity,
                           double capacity, double fill_ratio,
                           bool use_capacity,
                           double &output_quantity) noexcept {
  if (!std::isfinite(requested_quantity) || requested_quantity < 0.0 ||
      !std::isfinite(remaining_quantity) || remaining_quantity < 0.0 ||
      !std::isfinite(capacity) || capacity < 0.0 ||
      !std::isfinite(fill_ratio) || fill_ratio < 0.0) {
    return NKB_STATUS_INVALID_VALUE;
  }

  const auto maximum = std::min(requested_quantity, remaining_quantity);
  output_quantity = use_capacity ? std::min(capacity, maximum)
                                 : std::min(requested_quantity * fill_ratio,
                                            remaining_quantity);
  if (!std::isfinite(output_quantity)) {
    return NKB_STATUS_OVERFLOW;
  }
  return NKB_STATUS_OK;
}

} // namespace nikaido::backtest
