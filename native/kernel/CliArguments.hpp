// native/kernel/CliArguments.hpp
#ifndef NIKAIDO_KERNEL_CLIARGUMENTS_HPP
#define NIKAIDO_KERNEL_CLIARGUMENTS_HPP

#include <optional>
#include <string>

namespace nikaido::kernel {

struct CliArguments {
  std::string command; // "backtest" | "evaluation"
  std::string execution_key;
  std::string config_path;
};

std::optional<CliArguments> parse_cli_arguments(int argc, char **argv);

} // namespace nikaido::kernel

#endif