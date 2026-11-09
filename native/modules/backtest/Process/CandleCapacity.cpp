#include "CandleCapacity.hpp"

#include <cmath>

namespace nikaido::backtest {

std::expected<double, CandleCapacityError>
candle_capacity(std::optional<double> volume, CandleVolumeType volume_type,
                double max_participation_rate) noexcept {
  if (!volume.has_value()) {
    return 0.0;
  }
  if (!std::isfinite(*volume) || *volume < 0.0) {
    return std::unexpected(CandleCapacityError::invalid_volume);
  }
  if (volume_type == CandleVolumeType::tick) {
    return std::unexpected(CandleCapacityError::unsupported_volume_type);
  }
  if (volume_type == CandleVolumeType::unavailable) {
    return 0.0;
  }
  if (volume_type != CandleVolumeType::traded) {
    return std::unexpected(CandleCapacityError::unsupported_volume_type);
  }
  if (!std::isfinite(max_participation_rate) || max_participation_rate < 0.0 ||
      max_participation_rate > 1.0) {
    return std::unexpected(CandleCapacityError::invalid_participation_rate);
  }

  const auto capacity = *volume * max_participation_rate;
  if (!std::isfinite(capacity)) {
    return std::unexpected(CandleCapacityError::overflow);
  }
  return capacity;
}

} // namespace nikaido::backtest
