#ifndef NIKAIDO_EVALUATION_PROCESS_FLUCTUATION_STRESS_METRICS_HPP
#define NIKAIDO_EVALUATION_PROCESS_FLUCTUATION_STRESS_METRICS_HPP

#include "nikaido_native.h"

#include <iguana/json_reader.hpp>

#include <cstdint>
#include <string_view>

namespace nikaido::evaluation {

std::int32_t calculate_persisted_fluctuation_stress_metrics(
    std::string_view result_json, double stress_parameter,
    NkbPersistedStressMetricsOutput &output);
std::int32_t calculate_persisted_fluctuation_stress_metrics_from_value(
    const iguana::jvalue &evaluation, double stress_parameter,
    NkbPersistedStressMetricsOutput &output);

} // namespace nikaido::evaluation

#endif
