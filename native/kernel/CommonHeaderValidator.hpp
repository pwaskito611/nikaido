// native/kernel/CommonHeaderValidator.hpp
#ifndef NIKAIDO_KERNEL_COMMONHEADERVALIDATOR_HPP
#define NIKAIDO_KERNEL_COMMONHEADERVALIDATOR_HPP

#include "iguana/json_reader.hpp"

#include <string_view>

namespace nikaido::kernel {

bool is_valid_execution_key(std::string_view key);

int validate_common_header(const iguana::jvalue &root,
                           std::string_view execution_key);

} // namespace nikaido::kernel

#endif