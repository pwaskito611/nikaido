#ifndef NIKAIDO_EVALUATION_ACTION_LOADRESULTSACTION_HPP
#define NIKAIDO_EVALUATION_ACTION_LOADRESULTSACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::evaluation {

std::int32_t load_results_action(const NkbApiRequest &request,
                                 NkbApiResponse &response);

} // namespace nikaido::evaluation

#endif
