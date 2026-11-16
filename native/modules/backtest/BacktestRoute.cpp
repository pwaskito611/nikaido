// native/modules/backtest/BacktestRoute.cpp
#include "BacktestRoute.hpp"

#include "modules/backtest/action/RunDatabaseBacktestAction.hpp"

namespace nikaido::backtest {

int route(std::string_view execution_key, const iguana::jvalue &root) {
  return run_database_backtest_action(root, execution_key);
}

} // namespace nikaido::backtest