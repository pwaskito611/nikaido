// native/modules/evaluation/EvaluationRoute.hpp
#ifndef NIKAIDO_EVALUATION_EVALUATIONROUTE_HPP
#define NIKAIDO_EVALUATION_EVALUATIONROUTE_HPP

#include "iguana/json_reader.hpp"

#include <string_view>

namespace nikaido::evaluation {

int route(std::string_view execution_key, const iguana::jvalue &root);

} // namespace nikaido::evaluation

#endif