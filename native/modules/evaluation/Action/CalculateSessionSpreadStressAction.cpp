#include "CalculateSessionSpreadStressAction.hpp"

#include "modules/evaluation/Process/SpreadStress.hpp"

#include <cmath>
#include <cstring>
#include <string>

namespace nikaido::evaluation {

std::int32_t
calculate_session_spread_stress_action(const NkbApiRequest &request,
                                       NkbApiResponse &response) {
  if (request.input == nullptr ||
      request.input_size != sizeof(NkbApiSessionSpreadStressInput) ||
      response.output == nullptr ||
      response.output_capacity < sizeof(NkbApiSessionSpreadStressOutput)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto &input =
      *static_cast<const NkbApiSessionSpreadStressInput *>(request.input);
  auto &output =
      *static_cast<NkbApiSessionSpreadStressOutput *>(response.output);
  if (input.result_json == nullptr || *input.result_json == '\0' ||
      !std::isfinite(input.addition_pips) || input.addition_pips < 0.0 ||
      (input.synthetic_spread != 0 && input.synthetic_spread != 1) ||
      input.output_capacity_limit == 0) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto envelope = "{\"result\":" + std::string(input.result_json) + "}";
  std::string json;
  const auto status = calculate_persisted_spread_stress(
      envelope, input.addition_pips, input.synthetic_spread != 0, json);
  if (status != NKB_STATUS_OK) {
    return status;
  }
  response.output_size = static_cast<std::uint64_t>(json.size());
  if (output.json == nullptr || output.json_capacity <= response.output_size ||
      output.json_capacity > input.output_capacity_limit) {
    return NKB_STATUS_OVERFLOW;
  }
  std::memcpy(output.json, json.data(), json.size());
  output.json[json.size()] = '\0';
  return NKB_STATUS_OK;
}

} // namespace nikaido::evaluation
