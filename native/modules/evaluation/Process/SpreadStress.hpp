#ifndef NIKAIDO_EVALUATION_PROCESS_SPREAD_STRESS_HPP
#define NIKAIDO_EVALUATION_PROCESS_SPREAD_STRESS_HPP

#include "nikaido_native.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace nikaido::evaluation {

std::int32_t calculate_persisted_spread_stress(
    std::string_view persisted_results_json, double addition_pips,
    bool synthetic_spread, std::string &output_json);

} // namespace nikaido::evaluation

#endif
