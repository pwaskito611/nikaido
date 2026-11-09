#include "IntrabarSimulation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace nikaido::backtest {
namespace {

constexpr std::uint64_t max_items = 100'000'000;

bool finite(double value) noexcept { return std::isfinite(value); }

double ohlc_price(const NkbCandle &candle, int field) noexcept {
  const std::array<double, 4> generic{candle.open, candle.high, candle.low,
                                      candle.close};
  const std::array<double, 4> bid{candle.bid_open, candle.bid_high,
                                  candle.bid_low, candle.bid_close};
  const std::array<double, 4> ask{candle.ask_open, candle.ask_high,
                                  candle.ask_low, candle.ask_close};
  const auto index = static_cast<std::size_t>(field);
  if (finite(generic[index])) {
    return generic[index];
  }

  const auto bid_value = bid[index];
  const auto ask_value = ask[index];
  const bool has_bid = finite(bid_value);
  const bool has_ask = finite(ask_value);
  if (has_bid && has_ask) {
    return (bid_value + ask_value) / 2.0;
  }
  return has_bid ? bid_value : ask_value;
}

double quote_price(const NkbCandle &candle, bool is_bid, int phase) noexcept {
  const std::array<double, 4> bid{candle.bid_open, candle.bid_high,
                                  candle.bid_low, candle.bid_close};
  const std::array<double, 4> ask{candle.ask_open, candle.ask_high,
                                  candle.ask_low, candle.ask_close};
  const auto &quotes = is_bid ? bid : ask;

  switch (phase) {
  case NKB_PHASE_OPEN:
    return quotes[0];
  case NKB_PHASE_LOW:
    return quotes[2];
  case NKB_PHASE_HIGH:
    return quotes[1];
  case NKB_PHASE_CLOSE:
    return quotes[3];
  default: {
    const auto low = quotes[2];
    const auto high = quotes[1];
    if (!finite(low) || !finite(high)) {
      return std::numeric_limits<double>::quiet_NaN();
    }
    const auto midpoint = (low + high) / 2.0;
    if (phase == NKB_PHASE_MID_LOW) {
      return (low + midpoint) / 2.0;
    }
    if (phase == NKB_PHASE_MIDPOINT) {
      return midpoint;
    }
    return (midpoint + high) / 2.0;
  }
  }
}

std::array<double, 2> complete_quote(double bid, double ask,
                                     double reference_price,
                                     double average_spread) noexcept {
  if (!finite(average_spread) || average_spread <= 0.0) {
    return {bid, ask};
  }
  if (!finite(bid) && !finite(ask)) {
    return {reference_price - average_spread / 2.0,
            reference_price + average_spread / 2.0};
  }
  if (!finite(bid) && finite(ask)) {
    bid = ask - average_spread;
  }
  if (!finite(ask) && finite(bid)) {
    ask = bid + average_spread;
  }
  return {bid, ask};
}

double average_spread(const NkbCandle &candle) noexcept {
  const std::array<std::pair<double, double>, 4> quotes{{
      {candle.bid_open, candle.ask_open},
      {candle.bid_high, candle.ask_high},
      {candle.bid_low, candle.ask_low},
      {candle.bid_close, candle.ask_close},
  }};
  double total = 0.0;
  std::size_t count = 0;
  for (const auto &[bid, ask] : quotes) {
    if (finite(bid) && finite(ask) && ask >= bid) {
      total += ask - bid;
      ++count;
    }
  }
  return count == 0 ? std::numeric_limits<double>::quiet_NaN()
                    : total / static_cast<double>(count);
}

double reference_price(int phase, double open, double high, double low,
                       double close, double midpoint, double mid_low,
                       double mid_high) noexcept {
  switch (phase) {
  case NKB_PHASE_OPEN:
    return open;
  case NKB_PHASE_LOW:
    return low;
  case NKB_PHASE_MID_LOW:
    return mid_low;
  case NKB_PHASE_MIDPOINT:
    return midpoint;
  case NKB_PHASE_MID_HIGH:
    return mid_high;
  case NKB_PHASE_HIGH:
    return high;
  default:
    return close;
  }
}

} // namespace

std::int32_t build_intrabar(const NkbCandle *candles,
                            std::uint64_t candle_count,
                            NkbIntrabarPoint *output,
                            std::uint64_t output_capacity) noexcept {
  if ((candle_count > 0 && (candles == nullptr || output == nullptr)) ||
      candle_count > max_items ||
      candle_count > std::numeric_limits<std::uint64_t>::max() / 7 ||
      output_capacity < candle_count * 7) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  std::uint64_t output_index = 0;
  for (std::uint64_t index = 0; index < candle_count; ++index) {
    const auto &candle = candles[index];
    const auto open = ohlc_price(candle, 0);
    const auto close = ohlc_price(candle, 3);
    if (!finite(open) || !finite(close)) {
      return NKB_STATUS_INVALID_VALUE;
    }
    const auto raw_low = ohlc_price(candle, 2);
    const auto raw_high = ohlc_price(candle, 1);
    const auto low = std::min(
        {finite(raw_low) ? raw_low : std::min(open, close), open, close});
    const auto high = std::max(
        {finite(raw_high) ? raw_high : std::max(open, close), open, close});
    const auto midpoint = (low + high) / 2.0;
    const auto mid_low = (low + midpoint) / 2.0;
    const auto mid_high = (midpoint + high) / 2.0;
    const std::array<int, 7> bullish{
        NKB_PHASE_OPEN,     NKB_PHASE_LOW,      NKB_PHASE_MID_LOW,
        NKB_PHASE_MIDPOINT, NKB_PHASE_MID_HIGH, NKB_PHASE_HIGH,
        NKB_PHASE_CLOSE,
    };
    const std::array<int, 7> bearish{
        NKB_PHASE_OPEN,     NKB_PHASE_HIGH,    NKB_PHASE_MID_HIGH,
        NKB_PHASE_MIDPOINT, NKB_PHASE_MID_LOW, NKB_PHASE_LOW,
        NKB_PHASE_CLOSE,
    };
    const auto &phases = close < open ? bearish : bullish;
    const auto spread = average_spread(candle);
    const bool has_volume = finite(candle.volume);
    if (has_volume && candle.volume < 0.0) {
      return NKB_STATUS_INVALID_VALUE;
    }
    const auto volume_per_point =
        has_volume ? candle.volume / 7.0
                   : std::numeric_limits<double>::quiet_NaN();
    auto cumulative_volume =
        has_volume ? 0.0 : std::numeric_limits<double>::quiet_NaN();

    for (const auto phase : phases) {
      const auto reference = reference_price(phase, open, high, low, close,
                                             midpoint, mid_low, mid_high);
      auto [bid, ask] =
          complete_quote(quote_price(candle, true, phase),
                         quote_price(candle, false, phase), reference, spread);
      const auto mid =
          finite(bid) && finite(ask) ? (bid + ask) / 2.0 : reference;
      if (has_volume) {
        cumulative_volume += volume_per_point;
      }
      output[output_index++] = {phase,
                                mid,
                                high,
                                low,
                                bid,
                                ask,
                                volume_per_point,
                                cumulative_volume,
                                candle.volume_type};
    }
  }
  return NKB_STATUS_OK;
}

} // namespace nikaido::backtest
