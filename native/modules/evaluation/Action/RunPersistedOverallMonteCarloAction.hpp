#ifndef NIKAIDO_EVALUATION_ACTION_RUNPERSISTEDOVERALLMONTECARLOACTION_HPP
#define NIKAIDO_EVALUATION_ACTION_RUNPERSISTEDOVERALLMONTECARLOACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::evaluation {

std::int32_t
run_persisted_overall_monte_carlo_action(const NkbApiRequest &request,
                                         NkbApiResponse &response);

} // namespace nikaido::evaluation

#endif
