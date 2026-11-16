// native/kernel/NativeApiCall.hpp
#ifndef NIKAIDO_KERNEL_NATIVEAPICALL_HPP
#define NIKAIDO_KERNEL_NATIVEAPICALL_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::kernel {

template <typename Input, typename Output>
std::int32_t execute_api(std::uint32_t module, std::uint32_t operation,
                         const Input &input, Output &output,
                         std::uint64_t *output_size = nullptr) {
  NkbApiRequest request{};
  request.version = NKB_API_VERSION;
  request.module = module;
  request.operation = operation;
  request.input = &input;
  request.input_size = sizeof(input);

  NkbApiResponse response{};
  response.output = &output;
  response.output_capacity = sizeof(output);

  const auto status = nikaido_execute(&request, &response);
  if (output_size != nullptr) {
    *output_size = response.output_size;
  }
  return status;
}

} // namespace nikaido::kernel

#endif