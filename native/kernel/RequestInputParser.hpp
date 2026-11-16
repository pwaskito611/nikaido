// native/kernel/RequestInputParser.hpp
#ifndef NIKAIDO_KERNEL_REQUESTINPUTPARSER_HPP
#define NIKAIDO_KERNEL_REQUESTINPUTPARSER_HPP

#include "iguana/json_reader.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace nikaido::kernel {

const iguana::jvalue *member(const iguana::jvalue &value,
                             std::string_view key);

const iguana::jvalue &required(const iguana::jvalue &value,
                               std::string_view key);

std::string string_value(const iguana::jvalue &value, std::string_view field);
double number_value(const iguana::jvalue &value, std::string_view field);
std::uint64_t unsigned_value(const iguana::jvalue &value,
                             std::string_view field);
bool bool_value(const iguana::jvalue &value, std::string_view field);

} // namespace nikaido::kernel

#endif