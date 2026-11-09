#ifndef NIKAIDO_BACKTEST_CANDLE_CAPACITY_HPP
#define NIKAIDO_BACKTEST_CANDLE_CAPACITY_HPP

#include "modules/backtest/Domain/BacktestTypes.hpp"

#include <expected>
#include <optional>

namespace nikaido::backtest {

std::expected<double, CandleCapacityError>
candle_capacity(std::optional<double> volume, CandleVolumeType volume_type,
                double max_participation_rate) noexcept;

} // namespace nikaido::backtest

#endif
