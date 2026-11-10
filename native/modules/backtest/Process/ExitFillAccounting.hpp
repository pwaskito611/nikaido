#ifndef NIKAIDO_BACKTEST_EXIT_FILL_ACCOUNTING_HPP
#define NIKAIDO_BACKTEST_EXIT_FILL_ACCOUNTING_HPP

#include "nikaido_native.h"

#include <cstdint>
#include <expected>

namespace nikaido::backtest {

enum class ExitFillAccountingError {
  invalid_value,
  overflow,
};

std::expected<NkbBacktestExitFillResult, ExitFillAccountingError>
record_exit_fill(const NkbBacktestExitFillInput &input,
                 const double *trade_costs, std::uint64_t trade_cost_count);

} // namespace nikaido::backtest

#endif
