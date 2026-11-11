#include "nikaido/api.h"

#include "dispatcher.hpp"
#include "modules/evaluation/Repository/EvaluationResultRepository.hpp"

#include <exception>
#include <iostream>
#include <new>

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
  } catch (const nikaido::evaluation::repository::
               EvaluationResultWorkloadLimitExceeded &) {
    response->status = NKB_STATUS_EVALUATION_WORKLOAD_LIMIT_EXCEEDED;
    response->output_size = 0;
  } catch (const std::bad_alloc &) {
    response->status = request->module == NKB_API_MODULE_EVALUATION
                           ? NKB_STATUS_EVALUATION_WORKLOAD_LIMIT_EXCEEDED
                           : NKB_STATUS_INTERNAL_ERROR;
    response->output_size = 0;
  } catch (const std::exception &exception) {
    std::cerr << "Native API request failed: " << exception.what() << '\n';
    response->status = NKB_STATUS_INTERNAL_ERROR;
    response->output_size = 0;
  } catch (...) {
    response->status = NKB_STATUS_INTERNAL_ERROR;
    response->output_size = 0;
  }
  return response->status;
}
}
