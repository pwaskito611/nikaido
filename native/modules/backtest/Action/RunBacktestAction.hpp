#ifndef NIKAIDO_BACKTEST_ACTION_RUNBACKTESTACTION_HPP
#define NIKAIDO_BACKTEST_ACTION_RUNBACKTESTACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::backtest {

std::int32_t run_action(const NkbApiRequest &request, NkbApiResponse &response);

} // namespace nikaido::backtest

#endif
