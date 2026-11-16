// native/kernel/ConfigFileLoader.cpp
#include "kernel/ConfigFileLoader.hpp"

#include <fstream>
#include <iterator>

namespace nikaido::kernel {

std::optional<std::string> load_config_file(std::string_view path) {
  std::ifstream file{std::string(path), std::ios::binary};
  if (!file) {
    return std::nullopt;
  }
  return std::string{std::istreambuf_iterator<char>(file), {}};
}

} // namespace nikaido::kernel