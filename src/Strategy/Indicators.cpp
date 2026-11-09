#include "Indicators.hpp"

#include "FixedPoint.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace nikaido::strategy {
namespace {

constexpr std::size_t trend_period = 200;

std::expected<std::int64_t, StrategyError> next_ema(
    const std::optional<std::int64_t>& previous,
    std::int64_t price,
    std::int64_t period
)
{
    if (!previous.has_value()) {
        return price;
    }

    return round_divide(
        static_cast<__int128>(2) * price + static_cast<__int128>(period - 1) * *previous,
        period + 1
    );
}

} // namespace

std::expected<StrategyState, StrategyError> initialize_history(
    std::span<const double> completed_closes
)
{
    StrategyState state;
    state.completed_closes.reserve(std::min(completed_closes.size(), trend_period - 1));

    for (const auto close : completed_closes) {
        const auto close_raw = to_fixed(close);
        if (!close_raw) {
            return std::unexpected(close_raw.error());
        }

        const auto fast = next_ema(state.completed_fast, *close_raw, 20);
        const auto slow = next_ema(state.completed_slow, *close_raw, 50);
        if (!fast || !slow) {
            return std::unexpected(!fast ? fast.error() : slow.error());
        }

        state.completed_fast = *fast;
        state.completed_slow = *slow;
        append_close(state, *close_raw);
    }

    state.history_initialized = true;
    return state;
}

std::expected<CloseAnalysis, StrategyError> analyze_close(
    const StrategyState& state,
    double price
)
{
    const auto close = to_fixed(price);
    if (!close) {
        return std::unexpected(close.error());
    }

    const auto fast = next_ema(state.completed_fast, *close, 20);
    const auto slow = next_ema(state.completed_slow, *close, 50);
    if (!fast || !slow) {
        return std::unexpected(!fast ? fast.error() : slow.error());
    }

    auto pending_signal = StrategySignal::none;
    if (state.completed_closes.size() + 1 >= trend_period) {
        __int128 total = *close;
        for (const auto completed_close : state.completed_closes) {
            total += completed_close;
        }
        const auto trend_average = round_divide(total, trend_period);
        if (!trend_average) {
            return std::unexpected(trend_average.error());
        }

        const bool crossed_up = state.completed_fast.has_value()
            && state.completed_slow.has_value()
            && *state.completed_fast <= *state.completed_slow
            && *fast > *slow;
        const bool crossed_down = state.completed_fast.has_value()
            && state.completed_slow.has_value()
            && *state.completed_fast >= *state.completed_slow
            && *fast < *slow;
        pending_signal = crossed_up && *close > *trend_average
            ? StrategySignal::long_position
            : crossed_down && *close < *trend_average
                ? StrategySignal::short_position
                : StrategySignal::none;
    }

    return CloseAnalysis{*close, *fast, *slow, pending_signal};
}

void append_close(StrategyState& state, std::int64_t close)
{
    state.completed_closes.push_back(close);
    if (state.completed_closes.size() > trend_period - 1) {
        state.completed_closes.erase(state.completed_closes.begin());
    }
}

} // namespace nikaido::strategy
