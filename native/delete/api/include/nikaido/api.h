#ifndef NIKAIDO_API_H
#define NIKAIDO_API_H

#include "nikaido_native.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
  NKB_API_VERSION = 4,
  NKB_API_MODULE_BACKTEST = 1,
  NKB_API_MODULE_EVALUATION = 2,
  NKB_API_OPERATION_RUN = 1,
  NKB_API_OPERATION_RUN_DATABASE_BACKTEST = 2,
  NKB_API_OPERATION_LOAD_EVALUATION_RESULTS = 3,
  NKB_API_OPERATION_CALCULATE_EVALUATION_METRICS = 4,
  NKB_API_OPERATION_CALCULATE_PERSISTED_PAIR_METRICS = 5,
  NKB_API_OPERATION_RUN_PERSISTED_MONTE_CARLO = 6,
  NKB_API_OPERATION_CALCULATE_PERSISTED_STRESS_METRICS = 7,
  NKB_API_OPERATION_COMBINE_PERSISTED_OVERALL_EVALUATION = 8,
  NKB_API_OPERATION_CALCULATE_PERSISTED_SPREAD_STRESS = 9,
  NKB_API_OPERATION_LOAD_PERSISTED_EVALUATION_PAGE = 10,
  NKB_API_OPERATION_RUN_PERSISTED_OVERALL_MONTE_CARLO = 11,
  NKB_API_OPERATION_BUILD_SESSION_EVALUATION_PAGE = 12,
  NKB_API_OPERATION_CALCULATE_SESSION_STRESS_METRICS = 13,
  NKB_API_OPERATION_CALCULATE_SESSION_SPREAD_STRESS = 14,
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
  uint64_t pair_run_id;
  const char *from;
  const char *to;
  const char *execution_config_json;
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
  char timeframe_name[64];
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
  const char *host;
  const char *username;
  const char *password;
  const char *database;
  uint32_t port;
  uint64_t run_id;
  uint64_t pair_run_id;
} NkbApiEvaluationLoadInput;

typedef struct {
  char *json;
  uint64_t json_capacity;
} NkbApiEvaluationLoadOutput;

typedef struct {
  const char *host;
  const char *username;
  const char *password;
  const char *database;
  const char *configuration_json;
  const char *market_type_name;
  uint32_t port;
  uint64_t run_id;
  uint64_t pair_run_id;
  uint32_t page;
  uint32_t page_size;
  uint32_t cluster_count;
  uint32_t selected_cluster;
} NkbApiPersistedEvaluationPageInput;

typedef NkbApiEvaluationLoadOutput NkbApiPersistedEvaluationPageOutput;

typedef struct {
  const char *result_json;
  uint32_t page;
  uint32_t page_size;
  uint32_t cluster_count;
  uint32_t selected_cluster;
} NkbApiSessionEvaluationPageInput;

typedef NkbApiEvaluationLoadOutput NkbApiSessionEvaluationPageOutput;

typedef struct {
  const char *result_json;
  double stress_parameter;
} NkbApiSessionStressMetricsInput;

typedef NkbPersistedStressMetricsOutput NkbApiSessionStressMetricsOutput;

typedef struct {
  const char *result_json;
  double addition_pips;
  int32_t synthetic_spread;
  uint64_t output_capacity_limit;
} NkbApiSessionSpreadStressInput;

typedef NkbPersistedSpreadStressOutput NkbApiSessionSpreadStressOutput;

typedef NkbEvaluationMetricsInput NkbApiEvaluationMetricsInput;
typedef NkbEvaluationMetricsOutput NkbApiEvaluationMetricsOutput;
typedef NkbPersistedMonteCarloInput NkbApiPersistedMonteCarloInput;
typedef NkbPersistedOverallMonteCarloInput
    NkbApiPersistedOverallMonteCarloInput;
typedef NkbPersistedMonteCarloOutput NkbApiPersistedMonteCarloOutput;
typedef NkbPersistedStressMetricsInput NkbApiPersistedStressMetricsInput;
typedef NkbPersistedStressMetricsOutput NkbApiPersistedStressMetricsOutput;
typedef NkbPersistedSpreadStressInput NkbApiPersistedSpreadStressInput;
typedef NkbPersistedSpreadStressOutput NkbApiPersistedSpreadStressOutput;
typedef NkbPersistedOverallEvaluationInput
    NkbApiPersistedOverallEvaluationInput;
typedef NkbPersistedOverallEvaluationOutput
    NkbApiPersistedOverallEvaluationOutput;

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
