#ifndef NIKAIDO_BACKTEST_ENTRY_PREPARATION_HPP
#define NIKAIDO_BACKTEST_ENTRY_PREPARATION_HPP

#include "modules/backtest/Domain/BacktestTypes.hpp"
#include "nikaido_native.h"

#include <expected>

namespace nikaido::backtest {

std::expected<NkbBacktestEntryResult, EntryPreparationError>
prepare_entry(const NkbBacktestEntryInput &input);

std::expected<NkbBacktestMarginResult, MarginCheckError>
check_initial_margin(const NkbBacktestMarginInput &input);

} // namespace nikaido::backtest

#endif
