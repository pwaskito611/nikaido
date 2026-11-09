#include "PortfolioEventOrdering.hpp"

#include "nikaido_native.h"

#include <linq/core.hpp>
#include <linq/to_container.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>

namespace nikaido::backtest {
namespace {

constexpr std::uint64_t max_items = 100'000'000;

} // namespace

std::int32_t sort_portfolio_events(const NkbPortfolioSortEvent *events,
                                   std::uint64_t event_count,
                                   std::uint64_t *sorted_indices,
                                   bool portfolio_ordering) noexcept {
  if ((event_count > 0 && (events == nullptr || sorted_indices == nullptr)) ||
      event_count > max_items ||
      event_count > static_cast<std::uint64_t>(
                        std::numeric_limits<std::int64_t>::max())) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  try {
    auto indices = linq::range<std::uint64_t>(0, event_count) >>
                   linq::to_vector<std::uint64_t>();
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
