#ifndef NIKAIDO_EVALUATION_ACTION_CALCULATE_SESSION_STRESS_METRICS_ACTION_HPP
#define NIKAIDO_EVALUATION_ACTION_CALCULATE_SESSION_STRESS_METRICS_ACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::evaluation {

std::int32_t
calculate_session_stress_metrics_action(const NkbApiRequest &request,
                                        NkbApiResponse &response);

} // namespace nikaido::evaluation

#endif
