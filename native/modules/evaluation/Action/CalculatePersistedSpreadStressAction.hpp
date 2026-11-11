#ifndef NIKAIDO_EVALUATION_ACTION_CALCULATEPERSISTEDSPREADSTRESSACTION_HPP
#define NIKAIDO_EVALUATION_ACTION_CALCULATEPERSISTEDSPREADSTRESSACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::evaluation {

std::int32_t
calculate_persisted_spread_stress_action(const NkbApiRequest &request,
                                         NkbApiResponse &response);

} // namespace nikaido::evaluation

#endif
