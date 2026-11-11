#ifndef NIKAIDO_EVALUATION_PROCESS_PERFORMANCE_METRICS_HPP
#define NIKAIDO_EVALUATION_PROCESS_PERFORMANCE_METRICS_HPP

#include "nikaido_native.h"

#include <iguana/json_reader.hpp>

#include <cstdint>
#include <string_view>

namespace nikaido::evaluation {

std::int32_t calculate_performance_metrics(
    const NkbEvaluationMetricsInput &input,
    NkbEvaluationMetricsOutput &output);

std::int32_t calculate_persisted_pair_metrics(
    std::string_view results_json, NkbEvaluationMetricsOutput &output);
std::int32_t calculate_persisted_pair_metrics_from_envelope(
    const iguana::jvalue &envelope, NkbEvaluationMetricsOutput &output);

} // namespace nikaido::evaluation

#endif
