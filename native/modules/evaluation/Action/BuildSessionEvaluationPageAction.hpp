#ifndef NIKAIDO_EVALUATION_ACTION_BUILD_SESSION_EVALUATION_PAGE_ACTION_HPP
#define NIKAIDO_EVALUATION_ACTION_BUILD_SESSION_EVALUATION_PAGE_ACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::evaluation {

std::int32_t build_session_evaluation_page_action(const NkbApiRequest &request,
                                                  NkbApiResponse &response);

} // namespace nikaido::evaluation

#endif
