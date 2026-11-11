#ifndef NIKAIDO_EVALUATION_ACTION_CALCULATEPERFORMANCEMETRICSACTION_HPP
#define NIKAIDO_EVALUATION_ACTION_CALCULATEPERFORMANCEMETRICSACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::evaluation {

std::int32_t calculate_performance_metrics_action(const NkbApiRequest &request,
                                                  NkbApiResponse &response);

} // namespace nikaido::evaluation

#endif
