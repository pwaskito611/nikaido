// native/kernel/ConfigFileLoader.hpp
#ifndef NIKAIDO_KERNEL_CONFIGFILELOADER_HPP
#define NIKAIDO_KERNEL_CONFIGFILELOADER_HPP

#include <optional>
#include <string>
#include <string_view>

namespace nikaido::kernel {

std::optional<std::string> load_config_file(std::string_view path);

} // namespace nikaido::kernel

#endif