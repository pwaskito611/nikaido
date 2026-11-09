#ifndef NIKAIDO_BACKTEST_DOMAIN_TYPES_HPP
#define NIKAIDO_BACKTEST_DOMAIN_TYPES_HPP

#include <cstdint>

namespace nikaido::backtest {

enum class EntryRejection : std::int32_t {
  none = 0,
  below_minimum_quantity = 1,
};

enum class EntryPreparationError : std::int32_t {
  invalid_value = 1,
};

enum class MarginCheckError : std::int32_t {
  invalid_value = 1,
};

enum class CandleVolumeType : std::int32_t {
  unavailable = 0,
  traded = 1,
  tick = 2,
  unsupported = 3,
};

enum class CandleCapacityError : std::int32_t {
  invalid_volume = 1,
  invalid_participation_rate = 2,
  unsupported_volume_type = 3,
  overflow = 4,
};

enum class ExitRequest : std::int32_t {
  automatic = 0,
  stop_loss = 1,
  take_profit = 2,
  market = 3,
};

enum class ExitReason : std::int32_t {
  none = 0,
  stop_loss = 1,
  take_profit = 2,
  market = 3,
};

enum class PriceSource : std::int32_t {
  none = 0,
  bid = 1,
  ask = 2,
  mid = 3,
  stop_loss = 4,
  take_profit = 5,
};

enum class OrderExecutionError : std::int32_t {
  invalid_argument = 1,
  invalid_value = 2,
};

} // namespace nikaido::backtest

#endif
