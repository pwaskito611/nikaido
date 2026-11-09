#ifndef NIKAIDO_STRATEGY_MAIN_HPP
#define NIKAIDO_STRATEGY_MAIN_HPP

#include "Strategy/Models.hpp"

#include <cstdint>
#include <expected>
#include <optional>

namespace nikaido::strategy {

std::expected<StrategyExecutionResult, StrategyError>
main(const StrategyMarketEvent &event, const StrategyExecutionContext &context,
     std::optional<StrategyState> state);

} // namespace nikaido::strategy

#endif
