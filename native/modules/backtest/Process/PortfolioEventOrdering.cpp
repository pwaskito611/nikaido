#include "PortfolioEventOrdering.hpp"

#include "nikaido_native.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <numeric>
#include <vector>

namespace nikaido::backtest {
std::int32_t sort_portfolio_events(const NkbPortfolioSortEvent *events,
                                   std::uint64_t event_count,
                                   std::uint64_t *sorted_indices,
                                   bool portfolio_ordering) noexcept {
  if ((event_count > 0 && (events == nullptr || sorted_indices == nullptr))) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  if (event_count > std::vector<std::uint64_t>{}.max_size()) {
    return NKB_STATUS_OVERFLOW;
  }

  try {
    std::vector<std::uint64_t> indices(
        static_cast<std::size_t>(event_count));
    std::iota(indices.begin(), indices.end(), std::uint64_t{0});
    std::stable_sort(indices.begin(), indices.end(),
                     [events, portfolio_ordering](auto left, auto right) {
                       const auto &lhs = events[left];
                       const auto &rhs = events[right];
                       if (lhs.date_key != rhs.date_key) {
                         return lhs.date_key < rhs.date_key;
                       }
                       if (portfolio_ordering && lhs.is_exit != rhs.is_exit) {
                         return lhs.is_exit > rhs.is_exit;
                       }
                       if (portfolio_ordering &&
                           lhs.is_entry_fill != rhs.is_entry_fill) {
                         return lhs.is_entry_fill < rhs.is_entry_fill;
                       }
                       if (lhs.pair_rank != rhs.pair_rank) {
                         return lhs.pair_rank < rhs.pair_rank;
                       }
                       if (lhs.order_id != rhs.order_id) {
                         return lhs.order_id < rhs.order_id;
                       }
                       return lhs.sequence < rhs.sequence;
                     });
    std::copy(indices.begin(), indices.end(), sorted_indices);
  } catch (...) {
    return NKB_STATUS_INTERNAL_ERROR;
  }
  return NKB_STATUS_OK;
}

} // namespace nikaido::backtest
