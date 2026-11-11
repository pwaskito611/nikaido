#ifndef NIKAIDO_EVALUATION_ACTION_LOADPERSISTEDEVALUATIONPAGEACTION_HPP
#define NIKAIDO_EVALUATION_ACTION_LOADPERSISTEDEVALUATIONPAGEACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::evaluation {

std::int32_t load_persisted_evaluation_page_action(const NkbApiRequest &request,
                                                   NkbApiResponse &response);

} // namespace nikaido::evaluation

#endif
