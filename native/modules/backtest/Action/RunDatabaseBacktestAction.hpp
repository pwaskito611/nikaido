#ifndef NIKAIDO_BACKTEST_ACTION_RUNDATABASEBACKTESTACTION_HPP
#define NIKAIDO_BACKTEST_ACTION_RUNDATABASEBACKTESTACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::backtest {

std::int32_t run_database_action(const NkbApiRequest &request,
                                 NkbApiResponse &response);

} // namespace nikaido::backtest

#endif
