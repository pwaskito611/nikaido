#include "FixedPoint.hpp"

#include <cmath>
#include <limits>

namespace nikaido::strategy {

std::expected<std::int64_t, StrategyError> to_fixed(double value) noexcept
{
    if (!std::isfinite(value)) {
        return std::unexpected(StrategyError::invalid_value);
    }

    const auto scaled = std::round(static_cast<long double>(value) * fixed_point_scale);
    if (scaled < static_cast<long double>(std::numeric_limits<std::int64_t>::min())
        || scaled > static_cast<long double>(std::numeric_limits<std::int64_t>::max())) {
        return std::unexpected(StrategyError::overflow);
    }

    return static_cast<std::int64_t>(scaled);
}

std::expected<std::int64_t, StrategyError> round_divide(
    __int128 numerator,
    __int128 denominator
) noexcept
{
    if (denominator <= 0) {
        return std::unexpected(StrategyError::invalid_value);
    }

    auto quotient = numerator / denominator;
    const auto remainder = numerator % denominator;
    const auto absolute_remainder = remainder < 0 ? -remainder : remainder;
    if (absolute_remainder * 2 >= denominator) {
        quotient += numerator < 0 ? -1 : 1;
    }
    if (quotient < std::numeric_limits<std::int64_t>::min()
        || quotient > std::numeric_limits<std::int64_t>::max()) {
        return std::unexpected(StrategyError::overflow);
    }

    return static_cast<std::int64_t>(quotient);
}

} // namespace nikaido::strategy
