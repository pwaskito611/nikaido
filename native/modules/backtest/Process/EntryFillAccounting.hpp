#ifndef NIKAIDO_BACKTEST_ENTRY_FILL_ACCOUNTING_HPP
#define NIKAIDO_BACKTEST_ENTRY_FILL_ACCOUNTING_HPP

#include "nikaido_native.h"

#include <expected>

namespace nikaido::backtest {

enum class EntryFillAccountingError {
  invalid_value,
};

std::expected<NkbBacktestEntryFillResult, EntryFillAccountingError>
record_entry_fill(const NkbBacktestEntryFillInput &input);

} // namespace nikaido::backtest

#endif
