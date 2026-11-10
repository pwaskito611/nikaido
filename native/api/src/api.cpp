#include "nikaido/api.h"

#include "dispatcher.hpp"

#include <exception>

extern "C" {

int32_t nikaido_execute(const NkbApiRequest *request,
                        NkbApiResponse *response) {
  if (request == nullptr || response == nullptr) {
    return NKB_STATUS_INVALID_ARGUMENT;
  }
  response->status = NKB_STATUS_INVALID_ARGUMENT;
  response->output_size = 0;
  if (request->version != NKB_API_VERSION || request->input == nullptr ||
      response->output == nullptr) {
    response->status = NKB_STATUS_INVALID_ARGUMENT;
    return response->status;
  }

  try {
    response->status = nikaido::api::dispatch(*request, *response);
  } catch (...) {
    response->status = NKB_STATUS_INTERNAL_ERROR;
    response->output_size = 0;
  }
  return response->status;
}
}
