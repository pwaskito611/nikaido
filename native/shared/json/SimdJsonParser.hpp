#ifndef NIKAIDO_SHARED_JSON_SIMDJSON_PARSER_HPP
#define NIKAIDO_SHARED_JSON_SIMDJSON_PARSER_HPP

#include <iguana/json_reader.hpp>
#include <simdjson.h>

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace nikaido::json {

inline iguana::jvalue materialize(simdjson::dom::element element) {
  switch (element.type()) {
  case simdjson::dom::element_type::NULL_VALUE:
    return nullptr;
  case simdjson::dom::element_type::BOOL:
    return static_cast<bool>(element.get_bool());
  case simdjson::dom::element_type::INT64: {
    const auto value = static_cast<std::int64_t>(element.get_int64());
    if (value >= std::numeric_limits<int>::min() &&
        value <= std::numeric_limits<int>::max()) {
      return static_cast<int>(value);
    }
    return static_cast<double>(value);
  }
  case simdjson::dom::element_type::UINT64: {
    const auto value = static_cast<std::uint64_t>(element.get_uint64());
    if (value <= static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
      return static_cast<int>(value);
    }
    return static_cast<double>(value);
  }
  case simdjson::dom::element_type::DOUBLE:
    return static_cast<double>(element.get_double());
  case simdjson::dom::element_type::STRING:
    return std::string(static_cast<std::string_view>(element.get_string()));
  case simdjson::dom::element_type::ARRAY: {
    iguana::jarray values;
    for (const auto value : element.get_array()) {
      values.push_back(materialize(value));
    }
    return values;
  }
  case simdjson::dom::element_type::OBJECT: {
    iguana::jobject values;
    for (const auto field : element.get_object()) {
      values.emplace(std::string(field.key), materialize(field.value));
    }
    return values;
  }
  }
  throw std::invalid_argument("Persisted JSON contains an unknown value type.");
}

inline iguana::jvalue parse_persisted_json(std::string_view json) {
  simdjson::dom::parser parser;
  return materialize(parser.parse(json));
}

} // namespace nikaido::json

#endif
