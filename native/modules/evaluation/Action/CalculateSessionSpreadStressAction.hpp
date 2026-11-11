#ifndef NIKAIDO_EVALUATION_ACTION_CALCULATE_SESSION_SPREAD_STRESS_ACTION_HPP
#define NIKAIDO_EVALUATION_ACTION_CALCULATE_SESSION_SPREAD_STRESS_ACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::evaluation {

std::int32_t
calculate_session_spread_stress_action(const NkbApiRequest &request,
                                       NkbApiResponse &response);

} // namespace nikaido::evaluation

#endif
