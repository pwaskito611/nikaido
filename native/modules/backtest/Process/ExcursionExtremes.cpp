#include "ExcursionExtremes.hpp"

#include <cmath>

namespace nikaido::backtest {
namespace {

enum PriceSource : std::int32_t {
  low = 0,
  high = 1,
  bid_low = 2,
  bid_high = 3,
  ask_low = 4,
  ask_high = 5,
};

} // namespace

std::int32_t update_excursion_extremes(
    const NkbBacktestExcursionInput &input,
    NkbBacktestExcursionResult &output) noexcept {
  const auto valid_boolean = [](std::int32_t value) {
    return value == 0 || value == 1;
  };
  if (!valid_boolean(input.is_long) ||
      !valid_boolean(input.has_adverse_extreme) ||
      !valid_boolean(input.has_favorable_extreme) ||
      !valid_boolean(input.has_observed_price) ||
      !valid_boolean(input.has_stop_loss_distance) ||
      !valid_boolean(input.has_take_profit_distance) ||
      (input.has_adverse_extreme != 0 &&
       !std::isfinite(input.adverse_extreme)) ||
      (input.has_favorable_extreme != 0 &&
       !std::isfinite(input.favorable_extreme)) ||
      (input.has_observed_price != 0 &&
       (!std::isfinite(input.observed_price) ||
        !std::isfinite(input.stop_loss) ||
        !std::isfinite(input.take_profit))) ||
      (input.has_stop_loss_distance != 0 &&
       (!std::isfinite(input.stop_loss_distance) ||
        input.stop_loss_distance < 0.0)) ||
      (input.has_take_profit_distance != 0 &&
       (!std::isfinite(input.take_profit_distance) ||
        input.take_profit_distance < 0.0))) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  const bool is_long = input.is_long != 0;
  const auto adverse_quote = is_long ? input.bid_low : input.ask_high;
  const auto favorable_quote = is_long ? input.bid_high : input.ask_low;
  const auto adverse = std::isfinite(adverse_quote)
                           ? adverse_quote
                           : (is_long ? input.low : input.high);
  const auto favorable = std::isfinite(favorable_quote)
                             ? favorable_quote
                             : (is_long ? input.high : input.low);
  output = {};
  if (std::isfinite(adverse) && std::isfinite(favorable)) {
    const bool update_adverse =
        input.has_adverse_extreme == 0 ||
        (is_long ? adverse < input.adverse_extreme
                 : adverse > input.adverse_extreme);
    if (update_adverse) {
      output.update_adverse = 1;
      output.adverse_price = adverse;
      output.adverse_source = std::isfinite(adverse_quote)
                                  ? (is_long ? bid_low : ask_high)
                                  : (is_long ? low : high);
    }

    const bool update_favorable =
        input.has_favorable_extreme == 0 ||
        (is_long ? favorable > input.favorable_extreme
                 : favorable < input.favorable_extreme);
    if (update_favorable) {
      output.update_favorable = 1;
      output.favorable_price = favorable;
      output.favorable_source = std::isfinite(favorable_quote)
                                    ? (is_long ? bid_high : ask_low)
                                    : (is_long ? high : low);
    }
  }

  if (input.has_observed_price != 0) {
    const auto stop_loss_distance =
        std::round(std::abs(input.observed_price - input.stop_loss) *
                   1'000'000.0) /
        1'000'000.0;
    const auto take_profit_distance =
        std::round(std::abs(input.observed_price - input.take_profit) *
                   1'000'000.0) /
        1'000'000.0;
    if (!std::isfinite(stop_loss_distance) ||
        !std::isfinite(take_profit_distance)) {
      return NKB_STATUS_OVERFLOW;
    }

    output.update_stop_loss =
        input.has_stop_loss_distance == 0 ||
                stop_loss_distance < input.stop_loss_distance
            ? 1
            : 0;
    output.stop_loss_distance = stop_loss_distance;
    output.update_take_profit =
        input.has_take_profit_distance == 0 ||
                take_profit_distance < input.take_profit_distance
            ? 1
            : 0;
    output.take_profit_distance = take_profit_distance;
  }
  return NKB_STATUS_OK;
}

} // namespace nikaido::backtest