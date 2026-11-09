#ifndef NIKAIDO_STRATEGY_FIXED_POINT_HPP
#define NIKAIDO_STRATEGY_FIXED_POINT_HPP

#include "Enums.hpp"

#include <cstdint>
#include <expected>

namespace nikaido::strategy {

inline constexpr std::int64_t fixed_point_scale = 100'000'000;

std::expected<std::int64_t, StrategyError> to_fixed(double value) noexcept;
std::expected<std::int64_t, StrategyError> round_divide(
    __int128 numerator,
    __int128 denominator
) noexcept;

} // namespace nikaido::strategy

#endif
