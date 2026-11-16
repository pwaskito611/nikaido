// native/kernel/ResponseEmitter.hpp
#ifndef NIKAIDO_KERNEL_RESPONSEEMITTER_HPP
#define NIKAIDO_KERNEL_RESPONSEEMITTER_HPP

#include <string>
#include <string_view>

namespace nikaido::kernel {

std::string json_string(std::string_view value);

int emit_failure(std::string_view execution_key, std::string_view code,
                 std::string_view message, int exit_code);

int emit_completed(std::string_view execution_key,
                   std::string_view result_json);

} // namespace nikaido::kernel

#endif