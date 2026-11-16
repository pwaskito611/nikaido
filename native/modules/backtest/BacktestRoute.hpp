// native/modules/backtest/BacktestRoute.hpp
#ifndef NIKAIDO_BACKTEST_BACKTESTROUTE_HPP
#define NIKAIDO_BACKTEST_BACKTESTROUTE_HPP

#include "iguana/json_reader.hpp"

#include <string_view>

namespace nikaido::backtest {

int route(std::string_view execution_key, const iguana::jvalue &root);

} // namespace nikaido::backtest

#endif