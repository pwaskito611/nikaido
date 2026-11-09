#ifndef NIKAIDO_BACKTEST_INTRABAR_SIMULATION_HPP
#define NIKAIDO_BACKTEST_INTRABAR_SIMULATION_HPP

#include "nikaido_native.h"

#include <cstdint>

namespace nikaido::backtest {

std::int32_t build_intrabar(const NkbCandle *candles,
                            std::uint64_t candle_count,
                            NkbIntrabarPoint *output,
                            std::uint64_t output_capacity) noexcept;

} // namespace nikaido::backtest

#endif
