// native/kernel/ModuleRouter.hpp
#ifndef NIKAIDO_KERNEL_MODULEROUTER_HPP
#define NIKAIDO_KERNEL_MODULEROUTER_HPP

#include "iguana/json_reader.hpp"
#include "kernel/CliArguments.hpp"

namespace nikaido::kernel {

int route_request(const CliArguments &args, const iguana::jvalue &root);

} // namespace nikaido::kernel

#endif