#ifndef NIKAIDO_BACKTEST_PARTIAL_FILL_HPP
#define NIKAIDO_BACKTEST_PARTIAL_FILL_HPP

#include <cstdint>

namespace nikaido::backtest {

std::int32_t fill_quantity(double requested_quantity, double remaining_quantity,
                           double capacity, double fill_ratio,
                           bool use_capacity, double &output_quantity) noexcept;

} // namespace nikaido::backtest

#endif
