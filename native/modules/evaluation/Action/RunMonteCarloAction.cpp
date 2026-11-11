#include "RunMonteCarloAction.hpp"

#include "modules/evaluation/Process/MonteCarlo.hpp"

namespace nikaido::evaluation {

std::int32_t run_monte_carlo_action(const NkbApiRequest &request,
                                    NkbApiResponse &response) {
  if (request.input_size != sizeof(NkbApiMonteCarloInput) ||
      response.output_capacity < sizeof(NkbApiMonteCarloOutput)) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  const auto &input =
      *static_cast<const NkbApiMonteCarloInput *>(request.input);
  auto &output = *static_cast<NkbApiMonteCarloOutput *>(response.output);
  if (output.results == nullptr ||
      output.result_capacity < input.simulation_count) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }

  const auto status =
      monte_carlo(input.profit_loss, input.capital_at_open, input.trade_count,
                  input.simulation_count, input.trades_per_simulation,
                  input.method, input.risk_model, input.initial_capital,
                  input.random_seed, output.results);
  if (status == NKB_STATUS_OK) {
    response.output_size = sizeof(NkbApiMonteCarloOutput);
  }
  return status;
}

} // namespace nikaido::evaluation
