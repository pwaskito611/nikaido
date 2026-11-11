#ifndef NIKAIDO_EVALUATION_ACTION_RUNMONTECARLOACTION_HPP
#define NIKAIDO_EVALUATION_ACTION_RUNMONTECARLOACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::evaluation {

std::int32_t run_monte_carlo_action(const NkbApiRequest &request,
                                    NkbApiResponse &response);

} // namespace nikaido::evaluation

#endif
