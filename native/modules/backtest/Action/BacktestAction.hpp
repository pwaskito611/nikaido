#ifndef NIKAIDO_BACKTEST_ACTION_HPP
#define NIKAIDO_BACKTEST_ACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::backtest {

std::int32_t run_action(const NkbApiRequest &request, NkbApiResponse &response);
std::int32_t run_database_action(const NkbApiRequest &request,
                                NkbApiResponse &response);

}

#endif
