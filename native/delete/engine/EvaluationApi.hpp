#ifndef NIKAIDO_ENGINE_EVALUATION_API_HPP
#define NIKAIDO_ENGINE_EVALUATION_API_HPP

#include "iguana/json_reader.hpp"

#include <cstdint>
#include <string>

namespace nikaido::engine {

struct EvaluationApiResult {
  std::int32_t status;
  std::string code;
  std::string message;
  std::string result_json;
};

EvaluationApiResult run_evaluation_api(const iguana::jvalue &root);

} // namespace nikaido::engine

#endif
