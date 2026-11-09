#ifndef NIKAIDO_STRATEGY_ENUMS_HPP
#define NIKAIDO_STRATEGY_ENUMS_HPP

#include <cstdint>

namespace nikaido::strategy {

enum class IntrabarPhase : std::int32_t {
  open = 0,
  low = 1,
  mid_low = 2,
  midpoint = 3,
  mid_high = 4,
  high = 5,
  close = 6,
};

enum class StrategySignal : std::int32_t {
  none = 0,
  long_position = 1,
  short_position = 2,
  close = 3,
};

enum class StrategyError : std::int32_t {
  invalid_argument,
  invalid_value,
  overflow,
};

} // namespace nikaido::strategy

#endif
