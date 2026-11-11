#ifndef NIKAIDO_STRATEGY_PLUGIN_H
#define NIKAIDO_STRATEGY_PLUGIN_H

#include "nikaido_native.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { NKB_STRATEGY_PLUGIN_ABI_VERSION = 1 };

typedef void (*NkbStrategyPluginStateInit)(NkbStrategyState *);
typedef int32_t (*NkbStrategyPluginStateLoad)(
    NkbStrategyState *, int32_t, double, int32_t, double, const double *,
    uint64_t, int32_t, int32_t, const char *, const char *);
typedef int32_t (*NkbStrategyPluginEvaluate)(
    NkbStrategyState *, int32_t, const char *, double, double, double, int32_t,
    double, double, double, double, const double *, uint64_t, double, double,
    NkbStrategyDecision *);

typedef struct {
  uint32_t abi_version;
  uint32_t struct_size;
  const char *identifier;
  uint32_t strategy_version;
  const char *version;
  NkbStrategyPluginStateInit initialize_state;
  NkbStrategyPluginStateLoad load_state;
  NkbStrategyPluginEvaluate evaluate;
} NkbStrategyPluginApiV1;

typedef const NkbStrategyPluginApiV1 *
(*NkbStrategyPluginEntry)(uint32_t host_abi_version);

NIKAIDO_NATIVE_API const NkbStrategyPluginApiV1 *
nkb_strategy_plugin_v1(uint32_t host_abi_version);

#ifdef __cplusplus
}
#endif

#endif
