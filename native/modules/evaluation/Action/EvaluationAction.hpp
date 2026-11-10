#ifndef NIKAIDO_EVALUATION_ACTION_HPP
#define NIKAIDO_EVALUATION_ACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::evaluation {

std::int32_t run_monte_carlo_action(const NkbApiRequest &request,
                                    NkbApiResponse &response);

}

#endif
