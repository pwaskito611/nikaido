#ifndef NIKAIDO_EVALUATION_PROCESS_PERSISTED_EVALUATION_PAGE_HPP
#define NIKAIDO_EVALUATION_PROCESS_PERSISTED_EVALUATION_PAGE_HPP

#include <iguana/json_reader.hpp>

#include <cstdint>
#include <string>
#include <string_view>

namespace nikaido::evaluation {

std::string build_persisted_evaluation_page(std::string_view evaluation_json,
                                            std::uint32_t page,
                                            std::uint32_t page_size,
                                            std::uint32_t cluster_count,
                                            std::uint32_t selected_cluster);
std::string build_persisted_evaluation_page_from_value(
    iguana::jvalue evaluation, std::uint32_t page, std::uint32_t page_size,
    std::uint32_t cluster_count, std::uint32_t selected_cluster);

} // namespace nikaido::evaluation

#endif
