#ifndef NIKAIDO_API_DISPATCHER_HPP
#define NIKAIDO_API_DISPATCHER_HPP

#include "nikaido/api.h"

#include <cstdint>

namespace nikaido::api {

std::int32_t dispatch(const NkbApiRequest &request, NkbApiResponse &response);

} // namespace nikaido::api

#endif