#ifndef NIKAIDO_BACKTEST_PORTFOLIO_EVENT_ORDERING_HPP
#define NIKAIDO_BACKTEST_PORTFOLIO_EVENT_ORDERING_HPP

#include "nikaido_native.h"

#include <cstdint>

namespace nikaido::backtest {

std::int32_t sort_portfolio_events(const NkbPortfolioSortEvent *events,
                                   std::uint64_t event_count,
                                   std::uint64_t *sorted_indices,
                                   bool portfolio_ordering) noexcept;

} // namespace nikaido::backtest

#endif
