#ifndef NIKAIDO_API_H
#define NIKAIDO_API_H

#include "nikaido_native.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
  NKB_API_VERSION = 1,
  NKB_API_MODULE_BACKTEST = 1,
  NKB_API_MODULE_EVALUATION = 2,
  NKB_API_OPERATION_RUN = 1,
  NKB_API_OPERATION_RUN_DATABASE_BACKTEST = 2,
};

typedef struct {
  const NkbBacktestInputCandle *candles;
  uint64_t candle_count;
  const NkbBacktestRuntimeConfig *config;
  const NkbBacktestCashFlow *cash_flows;
  uint64_t cash_flow_count;
} NkbApiBacktestRunInput;

typedef struct {
  NkbBacktestRuntimeDecision *decisions;
  uint64_t decision_capacity;
  NkbBacktestRuntimeOrder *orders;
  uint64_t order_capacity;
  NkbBacktestRuntimeFill *fills;
  uint64_t fill_capacity;
  NkbBacktestRuntimeCashFlow *cash_flow_events;
  uint64_t cash_flow_event_capacity;
  NkbBacktestRuntimeResult *result;
} NkbApiBacktestRunOutput;

typedef struct {
  const char *host;
  const char *username;
  const char *password;
  const char *database;
  uint32_t port;
  uint64_t market_pair_id;
  uint64_t timeframe_type_id;
  const char *from;
  const char *to;
  NkbBacktestRuntimeConfig config;
} NkbApiDatabaseBacktestRunInput;

typedef struct {
  NkbBacktestInputCandle *candles;
  uint64_t candle_count;
  NkbBacktestRuntimeDecision *decisions;
  uint64_t decision_count;
  NkbBacktestRuntimeOrder *orders;
  uint64_t order_count;
  NkbBacktestRuntimeFill *fills;
  uint64_t fill_count;
  NkbBacktestRuntimeCashFlow *cash_flow_events;
  uint64_t cash_flow_event_count;
  NkbBacktestRuntimeResult result;
  double contract_size;
  double tick_size;
  double tick_value;
  double minimum_quantity;
  double quantity_step;
  double initial_margin_rate;
  int32_t quantity_unit;
} NkbApiDatabaseBacktestRunOutput;

typedef struct {
  const double *profit_loss;
  const double *capital_at_open;
  uint64_t trade_count;
  uint64_t simulation_count;
  uint64_t trades_per_simulation;
  int32_t method;
  int32_t risk_model;
  double initial_capital;
  uint32_t random_seed;
} NkbApiMonteCarloInput;

typedef struct {
  NkbMonteCarloResult *results;
  uint64_t result_capacity;
} NkbApiMonteCarloOutput;

typedef struct {
  uint32_t version;
  uint32_t module;
  uint32_t operation;
  const void *input;
  uint64_t input_size;
} NkbApiRequest;

typedef struct {
  int32_t status;
  void *output;
  uint64_t output_capacity;
  uint64_t output_size;
} NkbApiResponse;

NIKAIDO_NATIVE_API int32_t nikaido_execute(const NkbApiRequest *request,
                                           NkbApiResponse *response);

#ifdef __cplusplus
}
#endif

#endif
