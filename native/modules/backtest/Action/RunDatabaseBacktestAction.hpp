// native/modules/backtest/action/RunDatabaseBacktestAction.hpp
#ifndef NIKAIDO_BACKTEST_ACTION_RUNDATABASEBACKTESTACTION_HPP
#define NIKAIDO_BACKTEST_ACTION_RUNDATABASEBACKTESTACTION_HPP

#include "iguana/json_reader.hpp"

#include <string_view>

namespace nikaido::backtest {

int run_database_backtest_action(const iguana::jvalue &root,
                                 std::string_view execution_key);

} // namespace nikaido::backtest

#endif