// native/kernel/ModuleRouter.cpp
#include "kernel/ModuleRouter.hpp"

#include "modules/backtest/BacktestRoute.hpp"
#include "modules/evaluation/EvaluationRoute.hpp"

namespace nikaido::kernel {

int route_request(const CliArguments &args, const iguana::jvalue &root) {
  if (args.command == "evaluation") {
    return evaluation::route(args.execution_key, root);
  }
  return backtest::route(args.execution_key, root);
}

} // namespace nikaido::kernel