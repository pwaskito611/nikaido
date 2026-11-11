#include "BuildSessionEvaluationPageAction.hpp"

#include "modules/evaluation/Process/PersistedEvaluationPage.hpp"

#include <cstring>
#include <stdexcept>
#include <string>

namespace nikaido::evaluation {

std::int32_t build_session_evaluation_page_action(const NkbApiRequest &request,
                                                  NkbApiResponse &response) {
  if (request.input == nullptr ||
      request.input_size != sizeof(NkbApiSessionEvaluationPageInput) ||
      response.output == nullptr ||
      response.output_capacity < sizeof(NkbApiSessionEvaluationPageOutput)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto &input =
      *static_cast<const NkbApiSessionEvaluationPageInput *>(request.input);
  auto &output =
      *static_cast<NkbApiSessionEvaluationPageOutput *>(response.output);
  if (input.result_json == nullptr || *input.result_json == '\0' ||
      input.page == 0 || input.page_size == 0 || input.page_size > 50 ||
      input.cluster_count > 10 ||
      (input.cluster_count != 0 &&
       (input.selected_cluster == 0 ||
        input.selected_cluster > input.cluster_count))) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto envelope =
      "{\"pair_runs\":[{\"result\":" + std::string(input.result_json) + "}]}";
  const auto page = build_persisted_evaluation_page(
      envelope, input.page, input.page_size, input.cluster_count,
      input.selected_cluster);
  response.output_size = static_cast<std::uint64_t>(page.size());
  if (output.json == nullptr || output.json_capacity <= response.output_size) {
    return NKB_STATUS_OVERFLOW;
  }
  std::memcpy(output.json, page.data(), page.size());
  output.json[page.size()] = '\0';
  return NKB_STATUS_OK;
}

} // namespace nikaido::evaluation
