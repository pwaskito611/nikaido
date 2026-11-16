// native/kernel/CliArguments.cpp
#include "kernel/CliArguments.hpp"

#include <string_view>

namespace nikaido::kernel {

std::optional<CliArguments> parse_cli_arguments(int argc, char **argv) {
  if (argc != 6) {
    return std::nullopt;
  }
  const std::string_view command{argv[1]};
  if (command != "backtest" && command != "evaluation") {
    return std::nullopt;
  }
  if (std::string_view(argv[2]) != "--key" ||
      std::string_view(argv[4]) != "--config") {
    return std::nullopt;
  }
  return CliArguments{std::string(command), argv[3], argv[5]};
}

} // namespace nikaido::kernel