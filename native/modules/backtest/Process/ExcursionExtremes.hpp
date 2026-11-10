#ifndef NIKAIDO_BACKTEST_EXCURSION_EXTREMES_HPP
#define NIKAIDO_BACKTEST_EXCURSION_EXTREMES_HPP

#include "nikaido_native.h"

#include <cstdint>

namespace nikaido::backtest {

std::int32_t update_excursion_extremes(
    const NkbBacktestExcursionInput &input,
    NkbBacktestExcursionResult &output) noexcept;

} // namespace nikaido::backtest

#endif