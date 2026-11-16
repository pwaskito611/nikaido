#ifndef NIKAIDO_STRATEGY_PLUGIN_H
#define NIKAIDO_STRATEGY_PLUGIN_H

#include "nikaido_native.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { NKB_STRATEGY_PLUGIN_ABI_VERSION = 2 };

typedef void (*NkbStrategyPluginStateInit)(NkbStrategyState *);
typedef int32_t (*NkbStrategyPluginStateLoad)(
    NkbStrategyState *, int32_t, double, int32_t, double, const double *,
    uint64_t, int32_t, int32_t, const char *, const char *);
typedef int32_t (*NkbStrategyPluginEvaluateV2)(
  NkbStrategyState *, const NkbStrategyEvent *, const NkbStrategyContext *,
  NkbStrategyDecision *);

typedef struct {
  uint32_t abi_version;
  uint32_t struct_size;
  const char *identifier;
  uint32_t strategy_version;
  const char *version;
  NkbStrategyPluginStateInit initialize_state;
  NkbStrategyPluginStateLoad load_state;
  NkbStrategyPluginEvaluateV2 evaluate;
} NkbStrategyPluginApiV2;

typedef const NkbStrategyPluginApiV2 *
(*NkbStrategyPluginEntryV2)(uint32_t host_abi_version);

NIKAIDO_NATIVE_API const NkbStrategyPluginApiV2 *
nkb_strategy_plugin_v2(uint32_t host_abi_version);

#ifdef __cplusplus
}
#endif

#endif
