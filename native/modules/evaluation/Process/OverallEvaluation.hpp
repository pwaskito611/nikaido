#ifndef NIKAIDO_EVALUATION_PROCESS_OVERALL_EVALUATION_HPP
#define NIKAIDO_EVALUATION_PROCESS_OVERALL_EVALUATION_HPP

#include <iguana/json_reader.hpp>

#include <string>
#include <string_view>

namespace nikaido::evaluation {

std::string
combine_persisted_overall_evaluation(std::string persisted_results_json,
                                     std::string_view configuration_json,
                                     std::string_view market_type_name,
                                     bool include_decisions = true);
iguana::jvalue combine_persisted_overall_evaluation_value(
    std::string persisted_results_json,
    std::string_view configuration_json,
    std::string_view market_type_name, bool include_decisions = true,
    bool include_performance_metrics = true);

} // namespace nikaido::evaluation

#endif
