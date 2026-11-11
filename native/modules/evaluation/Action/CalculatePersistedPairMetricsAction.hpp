#ifndef NIKAIDO_EVALUATION_ACTION_CALCULATEPERSISTEDPAIRMETRICSACTION_HPP
#define NIKAIDO_EVALUATION_ACTION_CALCULATEPERSISTEDPAIRMETRICSACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::evaluation {

std::int32_t
calculate_persisted_pair_metrics_action(const NkbApiRequest &request,
                                        NkbApiResponse &response);

} // namespace nikaido::evaluation

#endif
