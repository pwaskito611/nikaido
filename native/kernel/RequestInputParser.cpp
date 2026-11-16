// native/kernel/RequestInputParser.cpp
#include "kernel/RequestInputParser.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace nikaido::kernel {

const iguana::jvalue *member(const iguana::jvalue &value,
                             std::string_view key) {
  if (!value.is_object()) {
    return nullptr;
  }
  const auto &fields = std::get<iguana::jobject>(value);
  const auto found = fields.find(std::string(key));
  return found == fields.end() ? nullptr : &found->second;
}

const iguana::jvalue &required(const iguana::jvalue &value,
                               std::string_view key) {
  const auto *field = member(value, key);
  if (field == nullptr) {
    throw std::invalid_argument("Missing API input field: " +
                                std::string(key));
  }
  return *field;
}

std::string string_value(const iguana::jvalue &value,
                         std::string_view field) {
  if (!value.is_string()) {
    throw std::invalid_argument("API field must be a string: " +
                                std::string(field));
  }
  return value.get<std::string>();
}

double number_value(const iguana::jvalue &value, std::string_view field) {
  if (!value.is_number()) {
    throw std::invalid_argument("API field must be numeric: " +
                                std::string(field));
  }
  const auto number = value.is_int() ? static_cast<double>(value.get<int>())
                                     : value.get<double>();
  if (!std::isfinite(number)) {
    throw std::invalid_argument("API field must be finite: " +
                                std::string(field));
  }
  return number;
}

std::uint64_t unsigned_value(const iguana::jvalue &value,
                             std::string_view field) {
  const auto number = number_value(value, field);
  if (number < 0 || std::floor(number) != number ||
      number >= std::ldexp(1.0, std::numeric_limits<std::uint64_t>::digits)) {
    throw std::invalid_argument("API field must be an unsigned integer: " +
                                std::string(field));
  }
  return static_cast<std::uint64_t>(number);
}

bool bool_value(const iguana::jvalue &value, std::string_view field) {
  if (!value.is_bool()) {
    throw std::invalid_argument("API field must be boolean: " +
                                std::string(field));
  }
  return value.get<bool>();
}

} // namespace nikaido::kernel