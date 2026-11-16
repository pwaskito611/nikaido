#include "StrategyPlugin.hpp"

#include <cstdlib>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#ifndef NIKAIDO_DEFAULT_STRATEGY_LIBRARY
#define NIKAIDO_DEFAULT_STRATEGY_LIBRARY                                       \
  "native/output/libnikaido_strategy_builtin.so"
#endif

namespace {

#if defined(_WIN32)
using LibraryHandle = HMODULE;
#else
using LibraryHandle = void *;
#endif

LibraryHandle open_library() {
  const auto *configured = std::getenv("NIKAIDO_STRATEGY_LIBRARY");
  std::string path = configured == nullptr ? std::string{} : configured;
  if (path.empty()) {
    path = NIKAIDO_DEFAULT_STRATEGY_LIBRARY;
  }
#if defined(_WIN32)
  auto handle = LoadLibraryA(path.c_str());
  if (handle == nullptr) {
    throw std::runtime_error("Unable to load the configured strategy plugin.");
  }
  return handle;
#else
  auto *handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (handle == nullptr) {
    const auto *error = dlerror();
    throw std::runtime_error(
        "Unable to load the configured strategy plugin: " +
        std::string(error == nullptr ? "unknown loader error" : error));
  }
  return handle;
#endif
}

const NkbStrategyPluginApiV2 *entry_point(LibraryHandle handle) {
#if defined(_WIN32)
  const auto symbol = GetProcAddress(handle, "nkb_strategy_plugin_v2");
#else
  dlerror();
  const auto symbol = dlsym(handle, "nkb_strategy_plugin_v2");
#endif
  if (symbol == nullptr) {
    throw std::runtime_error(
        "The strategy plugin does not export nkb_strategy_plugin_v2.");
  }
  const auto entry = reinterpret_cast<NkbStrategyPluginEntryV2>(symbol);
  const auto *api = entry(NKB_STRATEGY_PLUGIN_ABI_VERSION);
  if (api == nullptr || api->abi_version != NKB_STRATEGY_PLUGIN_ABI_VERSION ||
      api->struct_size < sizeof(NkbStrategyPluginApiV2) ||
      api->identifier == nullptr || api->version == nullptr ||
      api->initialize_state == nullptr || api->load_state == nullptr ||
      api->evaluate == nullptr) {
    throw std::runtime_error(
        "The strategy plugin has an incompatible or incomplete ABI.");
  }
  return api;
}

} // namespace

const NkbStrategyPluginApiV2 &loaded_strategy_plugin() {
  static const auto *api = [] {
    static const auto library = open_library();
    return entry_point(library);
  }();
  return *api;
}
