#ifndef NIKAIDO_EVALUATION_ACTION_COMBINEPERSISTEDOVERALLEVALUATIONACTION_HPP
#define NIKAIDO_EVALUATION_ACTION_COMBINEPERSISTEDOVERALLEVALUATIONACTION_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::evaluation {

std::int32_t
combine_persisted_overall_evaluation_action(const NkbApiRequest &request,
                                            NkbApiResponse &response);

} // namespace nikaido::evaluation

#endif
