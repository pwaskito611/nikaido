#ifndef NIKAIDO_BACKTEST_ENTRY_NOTIONAL_DAYS_HPP
#define NIKAIDO_BACKTEST_ENTRY_NOTIONAL_DAYS_HPP

#include "nikaido_native.h"

#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace nikaido::backtest {

enum class EntryNotionalDaysError {
  invalid_input,
  exit_precedes_entry,
  insufficient_entry_quantity,
  overflow,
};

struct EntryNotionalDaysResult {
  double notional_days;
  std::vector<double> consumed_quantities;
  std::vector<NkbBacktestEntryLot> remaining_entry_lots;
};

std::expected<EntryNotionalDaysResult, EntryNotionalDaysError>
consume_entry_notional_days(std::span<const NkbBacktestEntryLot> entry_lots,
                            double exit_quantity, std::int64_t exit_timestamp);

} // namespace nikaido::backtest

#endif
