#ifndef NIKAIDO_NATIVE_H
#define NIKAIDO_NATIVE_H

#include <stdint.h>

#if defined(_WIN32)
#define NIKAIDO_NATIVE_API __declspec(dllexport)
#else
#define NIKAIDO_NATIVE_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    double open;
    double high;
    double low;
    double close;
    double bid_open;
    double bid_high;
    double bid_low;
    double bid_close;
    double ask_open;
    double ask_high;
    double ask_low;
    double ask_close;
    double volume;
    int32_t volume_type;
} NkbCandle;

typedef struct {
    NkbCandle candle;
    char timestamp[32];
    int64_t timestamp_micros;
    uint64_t id;
} NkbBacktestInputCandle;

typedef struct {
    int64_t id;
    int32_t event_type;
    int32_t status;
    int32_t has_ex_date;
    int64_t ex_date_timestamp_micros;
    int64_t available_timestamp_micros;
    double amount_per_unit;
} NkbBacktestCashFlow;

typedef struct {
    int64_t id;
    uint64_t market_pair_id;
    const char *event_type;
    const char *status;
    int32_t has_announced_at;
    int32_t has_ex_date;
    int32_t has_record_date;
    int32_t has_payable_at;
    int64_t announced_at_timestamp_micros;
    int64_t ex_date_timestamp_micros;
    int64_t record_date_timestamp_micros;
    int64_t payable_at_timestamp_micros;
    int64_t available_at_timestamp_micros;
    int64_t visible_at_timestamp_micros;
    double amount_per_unit;
    const char *source;
} NkbStrategyCashFlow;

typedef struct {
    uint64_t market_pair_id;
    uint64_t timeframe_type_id;
    const char *base;
    const char *quote;
    const NkbBacktestInputCandle *candles;
    uint64_t candle_count;
} NkbStrategyRelatedPairSeries;

typedef struct {
    uint64_t id;
    uint64_t fundamental_id;
    uint64_t market_pair_id;
    const char *fundamental_name;
    const char *category;
    const char *code;
    const char *name;
    const char *value_json;
    int64_t datetime_timestamp_micros;
    int64_t released_at_timestamp_micros;
    int64_t visible_at_timestamp_micros;
} NkbStrategyFundamentalObservation;

typedef struct {
    uint64_t id;
    uint64_t market_pair_id;
    const char *source;
    const char *title;
    const char *content;
    int64_t published_at_timestamp_micros;
    int64_t available_at_timestamp_micros;
    int64_t impact_starts_at_timestamp_micros;
    int64_t impact_ends_at_timestamp_micros;
    double relevance_score;
    double impact_score;
    double confidence_score;
    const char *assessment_method;
} NkbStrategyNewsItem;

typedef struct {
    uint64_t market_pair_id;
    uint64_t timeframe_type_id;
    const char *base;
    const char *quote;
    int32_t has_candle;
    NkbBacktestInputCandle candle;
} NkbStrategyRelatedPair;

typedef struct {
    uint64_t id;
    int32_t signal;
    int32_t entry_status;
    int32_t exit_status;
    int32_t is_closed;
    int32_t pending_exit_reason;
    double entry_price;
    double stop_loss;
    double take_profit;
    double strategy_quantity;
    double requested_position_size;
    double position_size;
    double remaining_entry_quantity;
    double remaining_position_size;
    double closed_position_size;
    double realized_profit_loss;
    int64_t open_timestamp_micros;
} NkbStrategyActiveOrder;

typedef struct {
    double current_capital;
    double pnl_per_price_unit;
    int32_t has_active_order;
    NkbStrategyActiveOrder active_order;
    const NkbStrategyRelatedPair *related_pairs;
    uint64_t related_pair_count;
    const NkbStrategyFundamentalObservation *fundamental_observations;
    uint64_t fundamental_observation_count;
    const NkbStrategyCashFlow *cash_flows;
    uint64_t cash_flow_count;
    const NkbStrategyNewsItem *news_items;
    uint64_t news_item_count;
} NkbStrategyContext;

typedef struct {
    int32_t phase;
    const char *timestamp;
    double current_price;
    double current_bid;
    double current_ask;
    int32_t has_previous_candle;
    double previous_low;
    double previous_high;
    double previous_bid_low;
    double previous_ask_high;
    const double *previous_closes;
    uint64_t previous_close_count;
} NkbStrategyEvent;

typedef struct {
    int64_t from_timestamp_micros;
    int64_t to_timestamp_micros;
    int32_t active_from_minute;
    int32_t active_until_minute;
    uint32_t excluded_weekdays_mask;
    double initial_capital;
    double quantity_step;
    double minimum_quantity;
    double quantity_multiplier;
    double pnl_per_price_unit;
    double initial_margin_rate;
    int32_t partial_fill_enabled;
    int32_t partial_fill_mode;
    int32_t unfilled_order_policy;
    double partial_fill_ratio;
    double max_participation_rate;
    int32_t slippage_enabled;
    int32_t slippage_mode;
    int32_t slippage_direction;
    int32_t slippage_distribution;
    double pip_size;
    double fixed_slippage;
    double minimum_slippage;
    double maximum_slippage;
    double slippage_mean;
    double slippage_standard_deviation;
    double base_slippage;
    double volatility_factor;
    double volume_impact_factor;
    double spread_factor;
    uint32_t random_seed;
    int32_t trade_costs_enabled;
    int32_t cash_flows_enabled;
    double trade_cost_rates[7];
    int32_t trade_cost_methods[7];
    int32_t trade_cost_component_enabled[7];
    int32_t trade_cost_applies_to[7];
    const NkbStrategyRelatedPairSeries *strategy_related_pairs;
    uint64_t strategy_related_pair_count;
    const NkbStrategyFundamentalObservation *strategy_fundamental_observations;
    uint64_t strategy_fundamental_observation_count;
    const NkbStrategyNewsItem *strategy_news_items;
    uint64_t strategy_news_item_count;
    const NkbStrategyCashFlow *strategy_cash_flows;
    uint64_t strategy_cash_flow_count;
} NkbBacktestRuntimeConfig;

typedef struct {
    char timestamp[32];
    int32_t phase;
    int32_t is_active;
    int32_t signal;
    int32_t has_stop_loss;
    double stop_loss;
    int32_t has_take_profit;
    double take_profit;
    int32_t has_quantity;
    double quantity;
    int32_t entry_status;
    int32_t rejection_reason;
    double mid;
    double source_high;
    double source_low;
    double bid;
    double ask;
    double volume;
    int32_t volume_type;
    uint64_t observation_order_id;
    int32_t has_observed_price;
    double observed_price;
    int32_t observed_price_source;
    int32_t update_adverse;
    double adverse_price;
    int32_t adverse_source;
    int32_t update_favorable;
    double favorable_price;
    int32_t favorable_source;
    int32_t update_stop_loss_distance;
    double stop_loss_distance;
    int32_t update_take_profit_distance;
    double take_profit_distance;
} NkbBacktestRuntimeDecision;

typedef struct {
    uint64_t id;
    int64_t open_timestamp_micros;
    int32_t signal;
    int32_t is_closed;
    char open_timestamp[32];
    char close_timestamp[32];
    double entry_price;
    double close_price;
    double stop_loss;
    double take_profit;
    double strategy_quantity;
    double quantity_multiplier;
    double pnl_multiplier;
    double requested_position_size;
    double position_size;
    double remaining_entry_quantity;
    double remaining_position_size;
    double closed_position_size;
    double cancelled_entry_quantity;
    double cancelled_exit_quantity;
    double requested_risk_amount;
    double risk_amount;
    double requested_initial_margin;
    double capital_at_open;
    double capital_after_close;
    double gross_realized_profit_loss;
    double realized_profit_loss;
    double profit_loss;
    int32_t close_reason;
    int32_t entry_price_source;
    int32_t pending_exit_reason;
    double pending_exit_quantity;
    uint64_t first_fill_index;
    uint64_t fill_count;
    double trade_cost_totals[7];
    uint64_t entry_decision_index;
} NkbBacktestRuntimeOrder;

typedef struct {
    uint64_t order_id;
    int32_t kind;
    int32_t price_source;
    int32_t phase;
    int32_t reason;
    char timestamp[32];
    double quantity;
    double requested_quantity;
    double remaining_quantity;
    double fill_ratio;
    int32_t status;
    double price;
    double gross_profit_loss;
    double net_profit_loss;
    double capital_after;
    double trade_costs[7];
} NkbBacktestRuntimeFill;

typedef struct {
    int64_t event_id;
    int32_t event_type;
    int32_t status;
    int64_t ex_date_timestamp_micros;
    int64_t available_timestamp_micros;
    uint64_t order_id;
    int64_t timestamp_micros;
    double quantity;
    double amount_per_unit;
    double amount;
} NkbBacktestRuntimeCashFlow;

typedef struct {
    double initial_capital;
    double ending_capital;
    double gross_realized_profit_loss;
    double realized_profit_loss;
    double total_trade_costs;
    double total_cash_flows;
    uint64_t processed_event_count;
    uint64_t order_count;
    uint64_t fill_count;
    uint64_t cash_flow_count;
} NkbBacktestRuntimeResult;

typedef struct {
    int32_t phase;
    double mid;
    double source_high;
    double source_low;
    double bid;
    double ask;
    double volume;
    double cumulative_volume;
    int32_t volume_type;
} NkbIntrabarPoint;

typedef struct {
    double final_equity;
    double maximum_drawdown_percent;
    double maximum_drawdown_amount;
} NkbMonteCarloResult;

typedef struct {
    double profit_loss;
    int32_t has_profit_loss;
    int32_t is_closed;
    int32_t portfolio_entry_rejected;
} NkbEvaluationMetricsTrade;

typedef struct {
    int64_t timestamp_micros;
    uint64_t order_index;
    uint64_t fill_index;
    double capital_after;
    int32_t portfolio_entry_rejected;
} NkbEvaluationMetricsMovement;

typedef struct {
    const NkbEvaluationMetricsTrade *trades;
    uint64_t trade_count;
    const NkbEvaluationMetricsMovement *movements;
    uint64_t movement_count;
    double initial_capital;
} NkbEvaluationMetricsInput;

typedef struct {
    int32_t has_profit_factor;
    double profit_factor;
    uint64_t closed_trade_count;
    double average_drawdown_percent;
    double maximum_drawdown_percent;
    double median_drawdown_percent;
} NkbEvaluationMetricsOutput;

typedef struct {
    const char *host;
    const char *username;
    const char *password;
    const char *database;
    uint32_t port;
    uint64_t run_id;
    uint64_t pair_run_id;
    uint64_t simulation_count;
    uint64_t trades_per_simulation;
    int32_t method;
    int32_t risk_model;
    double initial_capital;
    double drawdown_threshold_percent;
    uint32_t random_seed;
} NkbPersistedMonteCarloInput;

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
    uint64_t simulation_count;
    uint64_t trades_per_simulation;
    int32_t method;
    int32_t risk_model;
    double initial_capital;
    double drawdown_threshold_percent;
    uint32_t random_seed;
} NkbPersistedOverallMonteCarloInput;

typedef struct {
    double final_equity_median;
    double final_equity_mean;
    double final_equity_p5;
    double final_equity_p25;
    double final_equity_p75;
    double final_equity_p95;
    double maximum_drawdown_percent_median;
    double maximum_drawdown_percent_p95;
    double maximum_drawdown_percent_worst;
    double maximum_drawdown_amount_median;
    double maximum_drawdown_amount_p95;
    double maximum_drawdown_amount_worst;
    double probability_of_loss;
    double probability_of_drawdown;
} NkbMonteCarloSummary;

typedef struct {
    double from;
    double to;
    uint64_t count;
} NkbMonteCarloHistogramBin;

typedef struct {
    NkbMonteCarloResult *results;
    uint64_t result_capacity;
    uint64_t trades_per_simulation;
    NkbMonteCarloSummary summary;
    NkbMonteCarloHistogramBin final_equity_histogram[10];
    NkbMonteCarloHistogramBin maximum_drawdown_percent_histogram[10];
} NkbPersistedMonteCarloOutput;

typedef struct {
    const char *host;
    const char *username;
    const char *password;
    const char *database;
    uint32_t port;
    uint64_t run_id;
    uint64_t pair_run_id;
    double stress_parameter;
    const char *configuration_json;
    const char *market_type_name;
} NkbPersistedStressMetricsInput;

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
  double addition_pips;
  int32_t synthetic_spread;
  uint64_t output_capacity_limit;
} NkbPersistedSpreadStressInput;

typedef struct {
  char *json;
  uint64_t json_capacity;
} NkbPersistedSpreadStressOutput;

typedef struct {
  const char *host;
  const char *username;
  const char *password;
  const char *database;
  const char *configuration_json;
  const char *market_type_name;
  uint32_t port;
  uint64_t run_id;
} NkbPersistedOverallEvaluationInput;

typedef struct {
  char *json;
  uint64_t json_capacity;
} NkbPersistedOverallEvaluationOutput;

typedef struct {
    int32_t has_profit_factor;
    double values[25];
} NkbStressMetrics;

typedef struct {
    NkbStressMetrics baseline;
    NkbStressMetrics scenario;
} NkbPersistedStressMetricsOutput;

typedef struct {
    int32_t phase;
    double mid;
    double bid;
    double ask;
    int32_t signal;
    double stop_loss;
    double take_profit;
    int32_t requested_reason;
} NkbBacktestExitInput;

typedef struct {
    int32_t reason;
    int32_t has_price;
    double price;
    int32_t price_source;
} NkbBacktestExitResult;

typedef struct {
    int32_t has_point_price;
    double point_price;
    double limit_price;
    int32_t is_buy;
    int32_t is_open;
} NkbBacktestLimitEntryInput;

typedef struct {
    int32_t has_fill;
    double reference_price;
} NkbBacktestLimitEntryResult;

typedef struct {
    double execution_price;
    double limit_price;
    int32_t is_buy;
} NkbBacktestLimitExecutionInput;

typedef struct {
    double price;
} NkbBacktestLimitExecutionResult;

typedef struct {
    int32_t has_price;
    double price;
    int32_t source;
} NkbBacktestObservedPriceResult;

typedef struct {
    double strategy_quantity;
    double quantity_step;
    double minimum_quantity;
    double position_multiplier;
    double pnl_per_price_unit;
    double requested_entry_price;
    double stop_loss;
} NkbBacktestEntryInput;

typedef struct {
    int32_t rejection_reason;
    double strategy_quantity;
    double requested_position_size;
    double pnl_multiplier;
    double requested_risk_amount;
} NkbBacktestEntryResult;

typedef struct {
    double position_size;
    double entry_price;
    double initial_margin_rate;
    double available_capital;
} NkbBacktestMarginInput;

typedef struct {
    double previous_entry_price;
    double previous_position_size;
    double previous_remaining_position_size;
    double remaining_entry_quantity;
    double fill_quantity;
    double fill_price;
    double stop_loss;
    double pnl_multiplier;
} NkbBacktestEntryFillInput;

typedef struct {
    int32_t is_long;
    double bid_low;
    double bid_high;
    double ask_low;
    double ask_high;
    double low;
    double high;
    int32_t has_adverse_extreme;
    double adverse_extreme;
    int32_t has_favorable_extreme;
    double favorable_extreme;
    int32_t has_observed_price;
    double observed_price;
    double stop_loss;
    double take_profit;
    int32_t has_stop_loss_distance;
    double stop_loss_distance;
    int32_t has_take_profit_distance;
    double take_profit_distance;
} NkbBacktestExcursionInput;

typedef struct {
    int32_t update_adverse;
    double adverse_price;
    int32_t adverse_source;
    int32_t update_favorable;
    double favorable_price;
    int32_t favorable_source;
    int32_t update_stop_loss;
    double stop_loss_distance;
    int32_t update_take_profit;
    double take_profit_distance;
} NkbBacktestExcursionResult;

typedef struct {
    double entry_price;
    double position_size;
    double risk_amount;
    double remaining_entry_quantity;
    double remaining_position_size;
    double fill_ratio;
    int32_t is_filled;
} NkbBacktestEntryFillResult;

typedef struct {
    double entry_price;
    double exit_price;
    double quantity;
    double pnl_multiplier;
    int32_t is_long;
    double remaining_position_size;
    double closed_position_size;
    int32_t has_close_price;
    double close_price;
    double realized_profit_loss;
    double gross_realized_profit_loss;
} NkbBacktestExitFillInput;

typedef struct {
    double gross_profit_loss;
    double net_profit_loss;
    double realized_profit_loss;
    double gross_realized_profit_loss;
    double total_costs;
    double remaining_position_size;
    double closed_position_size;
    double close_price;
    double filled_quantity;
    double fill_ratio;
    int32_t is_filled;
} NkbBacktestExitFillResult;

typedef struct {
  double filled_quantity;
  double pip_size;
  double base_slippage;
  double volatility_factor;
  double volume_impact_factor;
  double spread_factor;
  double maximum_slippage;
  double source_high;
  double source_low;
  double volume;
  double bid_open;
  double ask_open;
  double bid_close;
  double ask_close;
  int32_t volume_type;
  int32_t is_entry;
} NkbDynamicSlippageInput;

typedef struct {
  double reference_price;
  double slippage_pips;
  double pip_size;
  int32_t is_buy;
} NkbBacktestSlippageInput;

typedef struct {
    double minimum_slippage;
    double maximum_slippage;
    double mean;
    double standard_deviation;
    double uniform_first;
    double uniform_second;
    int32_t distribution;
} NkbBacktestRandomSlippageInput;

typedef struct {
  double entry_price;
  double exit_price;
  double quantity;
  double pnl_multiplier;
  int32_t is_long;
} NkbBacktestProfitLossInput;

typedef struct {
  double amount_per_unit;
  double quantity;
  int32_t is_long;
} NkbBacktestCashFlowInput;

typedef struct {
  int32_t include_cash_flows;
  int32_t event_type;
  int32_t has_ex_date;
  int64_t ex_date_timestamp_micros;
  int64_t available_timestamp_micros;
  int64_t candle_timestamp_micros;
  int32_t status;
  int32_t already_processed;
  int32_t has_open_position;
  double amount_per_unit;
  double quantity;
  int32_t is_long;
} NkbBacktestCashFlowEligibilityInput;

typedef struct {
  int32_t is_eligible;
  double amount;
} NkbBacktestCashFlowEligibilityResult;

typedef struct {
  double quantity;
  double price;
  int64_t timestamp;
} NkbBacktestEntryLot;

typedef struct {
  int32_t has_sufficient_capital;
  double required_initial_margin;
} NkbBacktestMarginResult;

typedef struct {
    int64_t date_key;
    uint64_t pair_rank;
    uint64_t order_id;
    uint64_t sequence;
    int32_t is_exit;
    int32_t is_entry_fill;
} NkbPortfolioSortEvent;

typedef struct {
    int32_t has_completed_fast;
    int64_t completed_fast;
    int32_t has_completed_slow;
    int64_t completed_slow;
    int64_t completed_closes[200];
    uint64_t completed_close_count;
    int32_t history_initialized;
    int32_t pending_signal;
    char open_candle_timestamp[32];
    char last_processed_close_timestamp[32];
} NkbStrategyState;

typedef struct {
    int32_t signal;
    int32_t has_stop_loss;
    int64_t stop_loss;
    int32_t has_take_profit;
    int64_t take_profit;
    int32_t has_quantity;
    int64_t quantity;
} NkbStrategyDecision;

enum {
    NKB_RUNTIME_ENTRY_NONE = 0,
    NKB_RUNTIME_ENTRY_FILLED = 1,
    NKB_RUNTIME_ENTRY_PARTIAL = 2,
    NKB_RUNTIME_ENTRY_PENDING = 3,
    NKB_RUNTIME_ENTRY_REJECTED = 4,
    NKB_RUNTIME_ENTRY_CANCELLED = 5,
    NKB_RUNTIME_REJECTION_NONE = 0,
    NKB_RUNTIME_REJECTION_MINIMUM_QUANTITY = 1,
    NKB_RUNTIME_REJECTION_INSUFFICIENT_MARGIN = 2,
    NKB_RUNTIME_FILL_ENTRY = 0,
    NKB_RUNTIME_FILL_EXIT = 1,
    NKB_RUNTIME_FILL_STATUS_FILLED = 1,
    NKB_RUNTIME_FILL_STATUS_PARTIAL = 2,
    NKB_STRATEGY_EXIT_NOT_REQUESTED = 0,
    NKB_STRATEGY_EXIT_PENDING = 1,
    NKB_STRATEGY_EXIT_PARTIALLY_FILLED = 2,
    NKB_STRATEGY_EXIT_FILLED = 3,
    NKB_STRATEGY_EXIT_CANCELLED = 4,
};

enum {
    NKB_PARTIAL_FILL_FIXED = 0,
    NKB_PARTIAL_FILL_VOLUME = 1,
    NKB_UNFILLED_ORDER_KEEP = 0,
    NKB_UNFILLED_ORDER_CANCEL = 1,
    NKB_SLIPPAGE_FIXED = 0,
    NKB_SLIPPAGE_DYNAMIC = 1,
    NKB_SLIPPAGE_RANDOM = 2,
    NKB_SLIPPAGE_ADVERSE_ONLY = 0,
    NKB_SLIPPAGE_RANDOM_DIRECTION = 1,
    NKB_SLIPPAGE_UNIFORM = 0,
    NKB_SLIPPAGE_NORMAL = 1,
    NKB_TRADE_COST_PER_ORDER = 0,
    NKB_TRADE_COST_TRANSACTION_VALUE_PERCENT = 1,
    NKB_TRADE_COST_PER_QUANTITY = 2,
    NKB_TRADE_COST_DAILY_NOTIONAL_PERCENT = 3,
    NKB_TRADE_COST_APPLIES_BOTH = 0,
    NKB_TRADE_COST_APPLIES_ENTRY = 1,
    NKB_TRADE_COST_APPLIES_EXIT = 2,
    NKB_CASH_FLOW_DIVIDEND_ADJUSTMENT = 1,
    NKB_CASH_FLOW_CONFIRMED = 1,
    NKB_CASH_FLOW_PAID = 2,
};

enum {
    NKB_PHASE_OPEN = 0,
    NKB_PHASE_LOW = 1,
    NKB_PHASE_MID_LOW = 2,
    NKB_PHASE_MIDPOINT = 3,
    NKB_PHASE_MID_HIGH = 4,
    NKB_PHASE_HIGH = 5,
    NKB_PHASE_CLOSE = 6,
};

enum {
  NKB_MONTE_CARLO_SHUFFLE = 0,
  NKB_MONTE_CARLO_BOOTSTRAP = 1,
  NKB_MONTE_CARLO_FIXED_PL = 0,
  NKB_MONTE_CARLO_COMPOUNDED_RETURN = 1,
};

enum {
  NKB_STATUS_OK = 0,
  NKB_STATUS_INVALID_ARGUMENT = 1,
  NKB_STATUS_INVALID_VALUE = 2,
  NKB_STATUS_OVERFLOW = 3,
  NKB_STATUS_INTERNAL_ERROR = 4,
  NKB_STATUS_UNSUPPORTED_VALUE = 5,
  NKB_STATUS_INVALID_CANDLE_RANGE = 6,
  NKB_STATUS_INVALID_TRADED_VOLUME = 7,
  NKB_STATUS_INVALID_SPREAD = 8,
  NKB_STATUS_INVALID_EXECUTION_PRICE = 9,
  NKB_STATUS_INVALID_PROFIT_LOSS = 10,
  NKB_STATUS_EXIT_PRECEDES_ENTRY = 11,
  NKB_STATUS_INSUFFICIENT_ENTRY_QUANTITY = 12,
  NKB_STATUS_INSUFFICIENT_MARGIN = 13,
  NKB_STATUS_INVALID_CONTRACT_SPECIFICATION = 14,
  NKB_STATUS_NO_MARKET_DATA = 15,
  NKB_STATUS_NO_EVALUATION_RESULTS = 16,
  NKB_STATUS_NO_CLOSED_EVALUATION_TRADES = 17,
  NKB_STATUS_INVALID_EVALUATION_TRADE = 18,
  NKB_STATUS_EVALUATION_WORKLOAD_LIMIT_EXCEEDED = 19,
  NKB_STATUS_NO_OBSERVED_SPREAD = 20,
};

NIKAIDO_NATIVE_API uint32_t nkb_abi_version(void);

NIKAIDO_NATIVE_API int32_t nkb_build_intrabar(
    const NkbCandle* candles,
    uint64_t candle_count,
    NkbIntrabarPoint* output,
    uint64_t output_capacity
);

NIKAIDO_NATIVE_API int32_t nkb_monte_carlo(
    const double* profit_loss,
    const double* capital_at_open,
    uint64_t trade_count,
    uint64_t simulation_count,
    uint64_t trades_per_simulation,
    int32_t method,
    int32_t risk_model,
    double initial_capital,
    uint32_t random_seed,
    NkbMonteCarloResult* output
);

NIKAIDO_NATIVE_API int32_t nkb_fill_quantity(
    double requested_quantity,
    double remaining_quantity,
    double capacity,
    double fill_ratio,
    int32_t use_capacity,
    double* output_quantity
);

NIKAIDO_NATIVE_API int32_t nkb_backtest_candle_capacity(
    int32_t has_volume,
    double volume,
    int32_t volume_type,
    double max_participation_rate,
    double* output_capacity
);

NIKAIDO_NATIVE_API int32_t nkb_trade_costs(
    const double* rates,
    const int32_t* methods,
    const int32_t* enabled,
    const int32_t* charge_order,
    uint64_t component_count,
    double quantity,
    double value_basis,
    double* output_costs
);

NIKAIDO_NATIVE_API int32_t nkb_backtest_transaction_costs(
    const double* rates,
    const int32_t* methods,
    const int32_t* enabled,
    const int32_t* applies_to,
    const int32_t* already_charged,
    uint64_t component_count,
    int32_t side,
    double position_quantity,
    double quantity_multiplier,
    double execution_price,
    double* output_costs,
    int32_t* output_applies,
    int32_t* output_newly_charged
);

NIKAIDO_NATIVE_API int32_t nkb_backtest_resolve_exit(
    const NkbBacktestExitInput* input,
    NkbBacktestExitResult* output
);

NIKAIDO_NATIVE_API int32_t nkb_backtest_resolve_order_exit(
    const NkbBacktestExitInput* input,
    int32_t has_open_position,
    int32_t strategy_close_requested,
    NkbBacktestExitResult* output
);

NIKAIDO_NATIVE_API int32_t nkb_backtest_resolve_limit_entry(
    const NkbBacktestLimitEntryInput* input,
    NkbBacktestLimitEntryResult* output
);

NIKAIDO_NATIVE_API int32_t nkb_backtest_limit_execution_price(
    const NkbBacktestLimitExecutionInput* input,
    NkbBacktestLimitExecutionResult* output
);

NIKAIDO_NATIVE_API int32_t nkb_backtest_observe_intrabar_price(
    int32_t phase,
    int32_t is_ask,
    const double* generic_prices,
    const double* bid_prices,
    const double* ask_prices,
    NkbBacktestObservedPriceResult* output
);

NIKAIDO_NATIVE_API int32_t nkb_backtest_prepare_entry(
    const NkbBacktestEntryInput* input,
    NkbBacktestEntryResult* output
);

NIKAIDO_NATIVE_API int32_t nkb_backtest_check_margin(
    const NkbBacktestMarginInput *input, NkbBacktestMarginResult *output);

NIKAIDO_NATIVE_API int32_t nkb_backtest_record_entry_fill(
    const NkbBacktestEntryFillInput *input, NkbBacktestEntryFillResult *output);

NIKAIDO_NATIVE_API int32_t nkb_backtest_update_excursion_extremes(
    const NkbBacktestExcursionInput *input,
    NkbBacktestExcursionResult *output);

NIKAIDO_NATIVE_API int32_t nkb_backtest_record_exit_fill(
    const NkbBacktestExitFillInput *input, const double *trade_costs,
    uint64_t trade_cost_count, NkbBacktestExitFillResult *output);

NIKAIDO_NATIVE_API int32_t nkb_backtest_apply_capital_adjustments(
    double current_capital, const double *adjustments,
    uint64_t adjustment_count, double *output_capital);

NIKAIDO_NATIVE_API int32_t nkb_backtest_accumulate_cost_totals(
    const double *current_totals, const double *costs, uint64_t cost_count,
    double *output_totals);

NIKAIDO_NATIVE_API int32_t nkb_backtest_dynamic_slippage(
    const NkbDynamicSlippageInput *input, double *output_slippage_pips);

NIKAIDO_NATIVE_API int32_t nkb_backtest_apply_slippage(
    const NkbBacktestSlippageInput *input, double *output_execution_price);

NIKAIDO_NATIVE_API int32_t nkb_backtest_sample_random_slippage(
    const NkbBacktestRandomSlippageInput *input, double *output_slippage_pips);

NIKAIDO_NATIVE_API int32_t nkb_backtest_realized_profit_loss(
    const NkbBacktestProfitLossInput *input, double *output_profit_loss);

NIKAIDO_NATIVE_API int32_t nkb_backtest_cash_flow_amount(
    const NkbBacktestCashFlowInput *input, double *output_amount);

NIKAIDO_NATIVE_API int32_t nkb_backtest_evaluate_cash_flow(
    const NkbBacktestCashFlowEligibilityInput *input,
    NkbBacktestCashFlowEligibilityResult *output);

NIKAIDO_NATIVE_API int32_t nkb_backtest_consume_entry_notional_days(
    const NkbBacktestEntryLot *entry_lots, uint64_t entry_lot_count,
    double exit_quantity, int64_t exit_timestamp, double *output_notional_days,
    double *output_consumed_quantities,
    NkbBacktestEntryLot *output_remaining_entry_lots);

NIKAIDO_NATIVE_API int32_t nkb_sort_portfolio_events(
    const NkbPortfolioSortEvent *events, uint64_t event_count,
    uint64_t *sorted_indices, int32_t portfolio_ordering);

NIKAIDO_NATIVE_API void nkb_strategy_state_init(NkbStrategyState* state);

NIKAIDO_NATIVE_API int32_t nkb_strategy_state_load(
    NkbStrategyState* state,
    int32_t has_completed_fast,
    double completed_fast,
    int32_t has_completed_slow,
    double completed_slow,
    const double* completed_closes,
    uint64_t completed_close_count,
    int32_t history_initialized,
    int32_t pending_signal,
    const char* open_candle_timestamp,
    const char* last_processed_close_timestamp
);

NIKAIDO_NATIVE_API int32_t nkb_strategy_step(
    NkbStrategyState* state,
    int32_t phase,
    const char* timestamp,
    double current_price,
    double current_bid,
    double current_ask,
    int32_t has_previous_candle,
    double previous_low,
    double previous_high,
    double previous_bid_low,
    double previous_ask_high,
    const double* previous_closes,
    uint64_t previous_close_count,
    double current_capital,
    double pnl_per_price_unit,
    NkbStrategyDecision* output
);

NIKAIDO_NATIVE_API int32_t nkb_strategy_step_v2(
    NkbStrategyState* state,
    const NkbStrategyEvent* event,
    const NkbStrategyContext* context,
    NkbStrategyDecision* output
);

NIKAIDO_NATIVE_API int32_t nkb_backtest_prepare_strategy(
    NkbStrategyState* state,
    int32_t has_previous_candle,
    const NkbCandle* previous_candle,
    const NkbBacktestInputCandle* candles,
    uint64_t candle_count,
    double current_capital,
    double pnl_per_price_unit,
    NkbStrategyDecision* output,
    uint64_t output_capacity
);

NIKAIDO_NATIVE_API int32_t nkb_backtest_run_v1(
    const NkbBacktestInputCandle* candles,
    uint64_t candle_count,
    const NkbBacktestRuntimeConfig* config,
    const NkbBacktestCashFlow* cash_flows,
    uint64_t cash_flow_count,
    NkbStrategyState* strategy_state,
    NkbBacktestRuntimeDecision* decisions,
    uint64_t decision_capacity,
    NkbBacktestRuntimeOrder* orders,
    uint64_t order_capacity,
    NkbBacktestRuntimeFill* fills,
    uint64_t fill_capacity,
    NkbBacktestRuntimeCashFlow* cash_flow_events,
    uint64_t cash_flow_event_capacity,
    NkbBacktestRuntimeResult* output
);

#ifdef __cplusplus
}
#endif

#endif
