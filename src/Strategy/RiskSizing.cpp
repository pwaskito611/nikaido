#include "RiskSizing.hpp"

#include "FixedPoint.hpp"

#include <cmath>
#include <cstdint>
#include <limits>

namespace nikaido::strategy {

std::expected<StrategyDecision, StrategyError> calculate_entry(
    const StrategyMarketEvent& event,
    const StrategyExecutionContext& context,
    StrategySignal signal
)
{
    StrategyDecision decision;
    if (!event.previous_candle.has_value()) {
        return decision;
    }

    const bool is_long = signal == StrategySignal::long_position;
    const auto& previous = *event.previous_candle;
    const auto quote_stop = is_long ? previous.bid_low : previous.ask_high;
    const auto fallback_stop = is_long ? previous.low : previous.high;
    const auto stop = std::isfinite(quote_stop) ? quote_stop : fallback_stop;
    const auto entry_quote = is_long ? event.current_ask : event.current_bid;
    const auto entry = std::isfinite(entry_quote) ? entry_quote : event.current_price;

    const auto entry_raw = to_fixed(entry);
    const auto stop_raw = to_fixed(stop);
    if (!entry_raw || !stop_raw) {
        return decision;
    }

    const auto risk_distance = static_cast<__int128>(*entry_raw) - *stop_raw;
    const auto absolute_risk = risk_distance < 0 ? -risk_distance : risk_distance;
    if (absolute_risk == 0
        || (is_long && *stop_raw >= *entry_raw)
        || (!is_long && *stop_raw <= *entry_raw)
        || !std::isfinite(context.current_capital)
        || context.current_capital <= 0.0) {
        return decision;
    }

    const auto capital_raw = to_fixed(context.current_capital);
    const auto multiplier_raw = to_fixed(context.pnl_per_price_unit);
    if (!capital_raw || !multiplier_raw) {
        return std::unexpected(!capital_raw ? capital_raw.error() : multiplier_raw.error());
    }
    if (*multiplier_raw <= 0) {
        return decision;
    }

    const auto risk_budget = round_divide(*capital_raw, 100);
    if (!risk_budget) {
        return std::unexpected(risk_budget.error());
    }
    const auto quantity = round_divide(
        static_cast<__int128>(*risk_budget) * fixed_point_scale * fixed_point_scale,
        absolute_risk * *multiplier_raw
    );
    if (!quantity) {
        return std::unexpected(quantity.error());
    }
    if (*quantity <= 0) {
        return decision;
    }

    const auto take_profit = is_long
        ? static_cast<__int128>(*entry_raw) + absolute_risk * 2
        : static_cast<__int128>(*entry_raw) - absolute_risk * 2;
    if (take_profit < std::numeric_limits<std::int64_t>::min()
        || take_profit > std::numeric_limits<std::int64_t>::max()) {
        return std::unexpected(StrategyError::overflow);
    }

    decision.signal = signal;
    decision.stop_loss = *stop_raw;
    decision.take_profit = static_cast<std::int64_t>(take_profit);
    decision.quantity = *quantity;
    return decision;
}

} // namespace nikaido::strategy
