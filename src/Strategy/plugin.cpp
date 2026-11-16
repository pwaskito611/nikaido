#include "nikaido_strategy_plugin.h"

extern "C" {

const NkbStrategyPluginApiV2 *
nkb_strategy_plugin_v2(uint32_t host_abi_version) {
  static const NkbStrategyPluginApiV2 api{
      .abi_version = NKB_STRATEGY_PLUGIN_ABI_VERSION,
      .struct_size = sizeof(NkbStrategyPluginApiV2),
      .identifier = "builtin",
      .strategy_version = 1,
      .version = "1.0.0",
      .initialize_state = nkb_strategy_state_init,
      .load_state = nkb_strategy_state_load,
      .evaluate = nkb_strategy_step_v2,
  };
  return host_abi_version == NKB_STRATEGY_PLUGIN_ABI_VERSION ? &api : nullptr;
}
}
