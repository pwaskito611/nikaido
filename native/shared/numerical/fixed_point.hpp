#ifndef NIKAIDO_BACKTEST_FIXED_POINT_HPP
#define NIKAIDO_BACKTEST_FIXED_POINT_HPP

#include <cstdint>
#include <expected>
#include <limits>
#include <string>
#include <string_view>

namespace nikaido::backtest {

enum class FixedPointError {
    invalid_decimal,
    overflow,
    division_by_zero,
};

inline constexpr std::int64_t fixed_point_scale = 100'000'000;

struct PriceTag {};
struct QuantityTag {};
struct MoneyTag {};

template<typename Tag>
class FixedPoint final {
public:
    static constexpr std::int32_t fractional_digits = 8;

    static constexpr FixedPoint from_raw(std::int64_t raw) noexcept
    {
        return FixedPoint(raw);
    }

    static std::expected<FixedPoint, FixedPointError> from_decimal(std::string_view text)
    {
        if (text.empty()) {
            return std::unexpected(FixedPointError::invalid_decimal);
        }

        std::size_t position = 0;
        bool is_negative = false;
        if (text[position] == '-' || text[position] == '+') {
            is_negative = text[position] == '-';
            ++position;
        }
        if (position == text.size()) {
            return std::unexpected(FixedPointError::invalid_decimal);
        }

        __int128 whole = 0;
        __int128 fraction = 0;
        std::int32_t fraction_digits_seen = 0;
        bool has_digit = false;
        bool has_decimal_point = false;
        bool round_up = false;

        for (; position < text.size(); ++position) {
            const auto character = text[position];
            if (character == '.' && !has_decimal_point) {
                has_decimal_point = true;
                continue;
            }
            if (character < '0' || character > '9') {
                return std::unexpected(FixedPointError::invalid_decimal);
            }

            has_digit = true;
            const auto digit = static_cast<std::int32_t>(character - '0');
            if (!has_decimal_point) {
                whole = whole * 10 + digit;
                if (whole > std::numeric_limits<std::int64_t>::max()) {
                    return std::unexpected(FixedPointError::overflow);
                }
                continue;
            }

            if (fraction_digits_seen < fractional_digits) {
                fraction = fraction * 10 + digit;
                ++fraction_digits_seen;
            } else if (fraction_digits_seen == fractional_digits) {
                round_up = digit >= 5;
                ++fraction_digits_seen;
            }
        }

        if (!has_digit) {
            return std::unexpected(FixedPointError::invalid_decimal);
        }
        while (fraction_digits_seen < fractional_digits) {
            fraction *= 10;
            ++fraction_digits_seen;
        }

        auto magnitude = whole * fixed_point_scale + fraction;
        if (round_up) {
            ++magnitude;
        }

        const auto limit = static_cast<__int128>(std::numeric_limits<std::int64_t>::max())
            + (is_negative ? 1 : 0);
        if (magnitude > limit) {
            return std::unexpected(FixedPointError::overflow);
        }

        const auto signed_value = is_negative ? -magnitude : magnitude;
        return FixedPoint(static_cast<std::int64_t>(signed_value));
    }

    constexpr std::int64_t raw() const noexcept
    {
        return raw_;
    }

    std::string to_string() const
    {
        const auto signed_raw = static_cast<__int128>(raw_);
        const auto magnitude = signed_raw < 0 ? -signed_raw : signed_raw;
        const auto whole = static_cast<std::uint64_t>(magnitude / fixed_point_scale);
        auto fraction = static_cast<std::uint64_t>(magnitude % fixed_point_scale);

        std::string result;
        if (signed_raw < 0) {
            result.push_back('-');
        }
        result.append(std::to_string(whole));

        if (fraction == 0) {
            return result;
        }

        constexpr auto digit_count = fractional_digits;
        char fraction_text[digit_count + 1]{};
        for (auto index = fraction_text; index < fraction_text + digit_count; ++index) {
            *index = '0';
        }
        for (std::int32_t index = digit_count - 1; index >= 0; --index) {
            fraction_text[index] = static_cast<char>('0' + fraction % 10);
            fraction /= 10;
        }
        auto fractional_end = fraction_text + digit_count;
        while (fractional_end > fraction_text && fractional_end[-1] == '0') {
            --fractional_end;
        }
        result.push_back('.');
        result.append(fraction_text, fractional_end);
        return result;
    }

private:
    explicit constexpr FixedPoint(std::int64_t raw) noexcept : raw_(raw) {}

    std::int64_t raw_;
};

using Price = FixedPoint<PriceTag>;
using Quantity = FixedPoint<QuantityTag>;
using Money = FixedPoint<MoneyTag>;

template<typename Tag>
std::expected<FixedPoint<Tag>, FixedPointError> add(
    FixedPoint<Tag> left,
    FixedPoint<Tag> right
)
{
    const auto value = static_cast<__int128>(left.raw()) + right.raw();
    if (value < std::numeric_limits<std::int64_t>::min()
        || value > std::numeric_limits<std::int64_t>::max()) {
        return std::unexpected(FixedPointError::overflow);
    }
    return FixedPoint<Tag>::from_raw(static_cast<std::int64_t>(value));
}

template<typename Tag>
std::expected<FixedPoint<Tag>, FixedPointError> subtract(
    FixedPoint<Tag> left,
    FixedPoint<Tag> right
)
{
    const auto value = static_cast<__int128>(left.raw()) - right.raw();
    if (value < std::numeric_limits<std::int64_t>::min()
        || value > std::numeric_limits<std::int64_t>::max()) {
        return std::unexpected(FixedPointError::overflow);
    }
    return FixedPoint<Tag>::from_raw(static_cast<std::int64_t>(value));
}

inline std::expected<Money, FixedPointError> multiply(Price price, Quantity quantity)
{
    auto product = static_cast<__int128>(price.raw()) * quantity.raw();
    constexpr auto divisor = static_cast<__int128>(fixed_point_scale);
    auto rounded = product / divisor;
    const auto remainder = product % divisor;
    if ((remainder < 0 ? -remainder : remainder) * 2 >= divisor) {
        rounded += product < 0 ? -1 : 1;
    }
    if (rounded < std::numeric_limits<std::int64_t>::min()
        || rounded > std::numeric_limits<std::int64_t>::max()) {
        return std::unexpected(FixedPointError::overflow);
    }
    return Money::from_raw(static_cast<std::int64_t>(rounded));
}

inline std::expected<Quantity, FixedPointError> divide(Money value, Price divisor)
{
    if (divisor.raw() == 0) {
        return std::unexpected(FixedPointError::division_by_zero);
    }

    auto numerator = static_cast<__int128>(value.raw()) * fixed_point_scale;
    auto denominator = static_cast<__int128>(divisor.raw());
    if (denominator < 0) {
        numerator = -numerator;
        denominator = -denominator;
    }
    auto rounded = numerator / denominator;
    const auto remainder = numerator % denominator;
    if ((remainder < 0 ? -remainder : remainder) * 2 >= denominator) {
        rounded += numerator < 0 ? -1 : 1;
    }
    if (rounded < std::numeric_limits<std::int64_t>::min()
        || rounded > std::numeric_limits<std::int64_t>::max()) {
        return std::unexpected(FixedPointError::overflow);
    }
    return Quantity::from_raw(static_cast<std::int64_t>(rounded));
}

inline std::expected<Price, FixedPointError> divide(Money value, Quantity divisor)
{
    if (divisor.raw() == 0) {
        return std::unexpected(FixedPointError::division_by_zero);
    }

    auto numerator = static_cast<__int128>(value.raw()) * fixed_point_scale;
    auto denominator = static_cast<__int128>(divisor.raw());
    if (denominator < 0) {
        numerator = -numerator;
        denominator = -denominator;
    }
    auto rounded = numerator / denominator;
    const auto remainder = numerator % denominator;
    if ((remainder < 0 ? -remainder : remainder) * 2 >= denominator) {
        rounded += numerator < 0 ? -1 : 1;
    }
    if (rounded < std::numeric_limits<std::int64_t>::min()
        || rounded > std::numeric_limits<std::int64_t>::max()) {
        return std::unexpected(FixedPointError::overflow);
    }
    return Price::from_raw(static_cast<std::int64_t>(rounded));
}

}

#endif
