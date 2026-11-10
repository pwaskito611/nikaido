#include "modules/backtest/Process/CandleCapacity.hpp"
#include "modules/backtest/Process/CapitalAccounting.hpp"
#include "modules/backtest/Process/CashFlowAmount.hpp"
#include "modules/backtest/Process/CashFlowEligibility.hpp"
#include "modules/backtest/Process/DynamicSlippage.hpp"
#include "modules/backtest/Process/EntryFillAccounting.hpp"
#include "modules/backtest/Process/EntryNotionalDays.hpp"
#include "modules/backtest/Process/ExcursionExtremes.hpp"
#include "modules/backtest/Process/EntryPreparation.hpp"
#include "modules/backtest/Process/ExitFillAccounting.hpp"
#include "modules/backtest/Process/IntrabarSimulation.hpp"
#include "modules/backtest/Process/OrderExecution.hpp"
#include "modules/backtest/Process/PartialFill.hpp"
#include "modules/backtest/Process/PortfolioEventOrdering.hpp"
#include "modules/backtest/Process/RandomSlippage.hpp"
#include "modules/backtest/Process/RealizedProfitLoss.hpp"
#include "modules/backtest/Process/SlippagePrice.hpp"
#include "modules/backtest/Process/TradeCostTotals.hpp"
#include "modules/backtest/Process/TradeCosts.hpp"

#include <cassert>
#include <cmath>
#include <limits>

namespace {

NkbBacktestExitInput input(double mid, double bid, double ask,
                           std::int32_t signal, double stop_loss,
                           double take_profit,
                           nikaido::backtest::ExitRequest reason =
                               nikaido::backtest::ExitRequest::automatic) {
  return {
      .phase = 0,
      .mid = mid,
      .bid = bid,
      .ask = ask,
      .signal = signal,
      .stop_loss = stop_loss,
      .take_profit = take_profit,
      .requested_reason = static_cast<std::int32_t>(reason),
  };
}

} // namespace

int main() {
  using nikaido::backtest::ExitReason;
  using nikaido::backtest::PriceSource;
  const auto missing = std::numeric_limits<double>::quiet_NaN();

  double adjusted_capital = 0.0;
  const double capital_adjustments[]{0.3, -0.1, -0.2};
  assert(nikaido::backtest::apply_capital_adjustments(
             10'000.0, capital_adjustments, 3, adjusted_capital) ==
         NKB_STATUS_OK);
  assert(adjusted_capital == 10'000.0);
  const double overflowing_adjustment[]{1.0e20};
  assert(nikaido::backtest::apply_capital_adjustments(
             10'000.0, overflowing_adjustment, 1, adjusted_capital) ==
         NKB_STATUS_OVERFLOW);
  assert(nikaido::backtest::apply_capital_adjustments(
             std::numeric_limits<double>::quiet_NaN(), nullptr, 0,
             adjusted_capital) == NKB_STATUS_INVALID_VALUE);

  const double prior_cost_totals[]{10.0, 0.1, 0.0};
  const double added_costs[]{2.5, 0.2, 0.0};
  double updated_cost_totals[3]{};
  assert(nikaido::backtest::accumulate_trade_cost_totals(
             prior_cost_totals, added_costs, 3, updated_cost_totals) ==
         NKB_STATUS_OK);
  assert(updated_cost_totals[0] == 12.5);
  assert(updated_cost_totals[1] == 0.3);
  assert(updated_cost_totals[2] == 0.0);
  const double invalid_cost_totals[]{-1.0, 0.0, 0.0};
  assert(nikaido::backtest::accumulate_trade_cost_totals(
             prior_cost_totals, invalid_cost_totals, 3, updated_cost_totals) ==
         NKB_STATUS_INVALID_VALUE);

  const auto capacity = nikaido::backtest::candle_capacity(
      100.0, nikaido::backtest::CandleVolumeType::traded, 0.25);
  assert(capacity && *capacity == 25.0);
  const auto missing_capacity = nikaido::backtest::candle_capacity(
      std::nullopt, nikaido::backtest::CandleVolumeType::tick, 0.25);
  assert(missing_capacity && *missing_capacity == 0.0);
  const auto tick_capacity = nikaido::backtest::candle_capacity(
      100.0, nikaido::backtest::CandleVolumeType::tick, 0.25);
  assert(!tick_capacity &&
         tick_capacity.error() ==
             nikaido::backtest::CandleCapacityError::unsupported_volume_type);
  const auto invalid_capacity = nikaido::backtest::candle_capacity(
      -1.0, nikaido::backtest::CandleVolumeType::traded, 0.25);
  assert(!invalid_capacity &&
         invalid_capacity.error() ==
             nikaido::backtest::CandleCapacityError::invalid_volume);

  const NkbDynamicSlippageInput dynamic_slippage_input{
      .filled_quantity = 10.0,
      .pip_size = 0.0001,
      .base_slippage = 1.0,
      .volatility_factor = 0.5,
      .volume_impact_factor = 2.0,
      .spread_factor = 0.5,
      .maximum_slippage = 12.0,
      .source_high = 1.102,
      .source_low = 1.1,
      .volume = 100.0,
      .bid_open = 1.1,
      .ask_open = 1.1002,
      .bid_close = 1.1,
      .ask_close = 1.1004,
      .volume_type = 1,
      .is_entry = 1,
  };
  const auto dynamic_slippage =
      nikaido::backtest::dynamic_slippage_pips(dynamic_slippage_input);
  assert(dynamic_slippage && *dynamic_slippage == 12.0);
  auto invalid_dynamic_slippage = dynamic_slippage_input;
  invalid_dynamic_slippage.source_high = 1.0;
  invalid_dynamic_slippage.source_low = 1.1;
  const auto invalid_range =
      nikaido::backtest::dynamic_slippage_pips(invalid_dynamic_slippage);
  assert(!invalid_range &&
         invalid_range.error() ==
             nikaido::backtest::DynamicSlippageError::invalid_candle_range);
  invalid_dynamic_slippage = dynamic_slippage_input;
  invalid_dynamic_slippage.volume_type = 2;
  const auto tick_volume =
      nikaido::backtest::dynamic_slippage_pips(invalid_dynamic_slippage);
  assert(!tick_volume &&
         tick_volume.error() ==
             nikaido::backtest::DynamicSlippageError::unsupported_volume);
  invalid_dynamic_slippage = dynamic_slippage_input;
  invalid_dynamic_slippage.ask_open = invalid_dynamic_slippage.bid_open - 0.1;
  const auto invalid_spread =
      nikaido::backtest::dynamic_slippage_pips(invalid_dynamic_slippage);
  assert(!invalid_spread &&
         invalid_spread.error() ==
             nikaido::backtest::DynamicSlippageError::invalid_spread);

  const auto buy_slippage = nikaido::backtest::apply_slippage(
      NkbBacktestSlippageInput{1.1, 2.0, 0.0001, 1});
  const auto sell_slippage = nikaido::backtest::apply_slippage(
      NkbBacktestSlippageInput{1.1, 2.0, 0.0001, 0});
  const auto explicit_pip_slippage = nikaido::backtest::apply_slippage(
      NkbBacktestSlippageInput{100.0, 3.0, 0.5, 1});
  assert(buy_slippage && *buy_slippage == 1.1002);
  assert(sell_slippage && *sell_slippage == 1.0998);
  assert(explicit_pip_slippage && *explicit_pip_slippage == 101.5);
  const auto invalid_execution_price = nikaido::backtest::apply_slippage(
      NkbBacktestSlippageInput{0.0001, 2.0, 0.0001, 0});
  assert(!invalid_execution_price &&
         invalid_execution_price.error() ==
             nikaido::backtest::SlippagePriceError::invalid_execution_price);

  const auto uniform_slippage = nikaido::backtest::sample_random_slippage(
      NkbBacktestRandomSlippageInput{1.0, 3.0, 0.0, 1.0, 0.25, 0.0, 0});
  const auto normal_slippage = nikaido::backtest::sample_random_slippage(
      NkbBacktestRandomSlippageInput{0.5, 1.5, 1.0, 10.0, 0.5, 0.25, 1});
  const auto clipped_normal_slippage = nikaido::backtest::sample_random_slippage(
      NkbBacktestRandomSlippageInput{0.5, 1.5, 1.0, 10.0, 0.5, 0.0, 1});
  assert(uniform_slippage && *uniform_slippage == 1.5);
  assert(normal_slippage && std::abs(*normal_slippage - 1.0) < 1e-12);
  assert(clipped_normal_slippage && *clipped_normal_slippage == 1.5);

  const auto long_profit = nikaido::backtest::realized_profit_loss(
      NkbBacktestProfitLossInput{100.0, 105.0, 2.0, 3.0, 1});
  const auto long_loss = nikaido::backtest::realized_profit_loss(
      NkbBacktestProfitLossInput{100.0, 95.0, 2.0, 3.0, 1});
  const auto short_profit = nikaido::backtest::realized_profit_loss(
      NkbBacktestProfitLossInput{100.0, 95.0, 2.0, 3.0, 0});
  const auto decimal_profit = nikaido::backtest::realized_profit_loss(
      NkbBacktestProfitLossInput{1.1, 1.4, 1.0, 1.0, 1});
  assert(long_profit && *long_profit == 30.0);
  assert(long_loss && *long_loss == -30.0);
  assert(short_profit && *short_profit == 30.0);
  assert(decimal_profit && *decimal_profit == 0.3);
  const auto invalid_profit_input = nikaido::backtest::realized_profit_loss(
      NkbBacktestProfitLossInput{100.0, 105.0, -2.0, 3.0, 1});
  assert(!invalid_profit_input &&
         invalid_profit_input.error() ==
             nikaido::backtest::RealizedProfitLossError::invalid_input);
  const auto profit_loss_overflow =
      nikaido::backtest::realized_profit_loss(NkbBacktestProfitLossInput{
          1.0, std::numeric_limits<double>::max(), 2.0, 2.0, 1});
  assert(!profit_loss_overflow &&
         profit_loss_overflow.error() ==
             nikaido::backtest::RealizedProfitLossError::overflow);

  const auto first_entry_fill = nikaido::backtest::record_entry_fill(
      NkbBacktestEntryFillInput{100.0, 0.0, 0.0, 2.0, 1.0, 101.0, 90.0, 2.0});
  assert(first_entry_fill);
  assert(first_entry_fill->entry_price == 101.0);
  assert(first_entry_fill->position_size == 1.0);
  assert(first_entry_fill->risk_amount == 22.0);
  assert(first_entry_fill->remaining_entry_quantity == 1.0);
  assert(first_entry_fill->remaining_position_size == 1.0);
  assert(first_entry_fill->fill_ratio == 0.5);
  assert(first_entry_fill->is_filled == 0);
  const auto next_entry_fill = nikaido::backtest::record_entry_fill(
      NkbBacktestEntryFillInput{101.0, 1.0, 1.0, 1.0, 1.0, 103.0, 90.0, 2.0});
  assert(next_entry_fill);
  assert(next_entry_fill->entry_price == 102.0);
  assert(next_entry_fill->position_size == 2.0);
  assert(next_entry_fill->risk_amount == 48.0);
  assert(next_entry_fill->remaining_entry_quantity == 0.0);
  assert(next_entry_fill->remaining_position_size == 2.0);
  assert(next_entry_fill->fill_ratio == 1.0);
  assert(next_entry_fill->is_filled == 1);
  const auto invalid_entry_fill = nikaido::backtest::record_entry_fill(
      NkbBacktestEntryFillInput{100.0, 1.0, 1.0, 1.0, -1.0, 101.0, 90.0, 2.0});
  assert(!invalid_entry_fill &&
         invalid_entry_fill.error() ==
             nikaido::backtest::EntryFillAccountingError::invalid_value);

  const double exit_costs[]{1.25, 0.75};
  const auto exit_fill = nikaido::backtest::record_exit_fill(
      NkbBacktestExitFillInput{
          .entry_price = 100.0,
          .exit_price = 105.0,
          .quantity = 2.0,
          .pnl_multiplier = 3.0,
          .is_long = 1,
          .remaining_position_size = 5.0,
          .closed_position_size = 0.0,
          .has_close_price = 0,
          .close_price = 0.0,
          .realized_profit_loss = 10.0,
          .gross_realized_profit_loss = 20.0,
      },
      exit_costs, 2);
  assert(exit_fill);
  assert(exit_fill->gross_profit_loss == 30.0);
  assert(exit_fill->net_profit_loss == 28.0);
  assert(exit_fill->realized_profit_loss == 38.0);
  assert(exit_fill->gross_realized_profit_loss == 50.0);
  assert(exit_fill->total_costs == 2.0);
  assert(exit_fill->remaining_position_size == 3.0);
  assert(exit_fill->closed_position_size == 2.0);
  assert(exit_fill->close_price == 105.0);
  const double next_exit_cost[]{2.0};
  const auto next_exit_fill = nikaido::backtest::record_exit_fill(
      NkbBacktestExitFillInput{
          .entry_price = 100.0,
          .exit_price = 110.0,
          .quantity = 1.0,
          .pnl_multiplier = 3.0,
          .is_long = 1,
          .remaining_position_size = 3.0,
          .closed_position_size = 2.0,
          .has_close_price = 1,
          .close_price = 105.0,
          .realized_profit_loss = 38.0,
          .gross_realized_profit_loss = 50.0,
      },
      next_exit_cost, 1);
  assert(next_exit_fill);
  assert(next_exit_fill->net_profit_loss == 28.0);
  assert(next_exit_fill->remaining_position_size == 2.0);
  assert(next_exit_fill->closed_position_size == 3.0);
  assert(std::abs(next_exit_fill->close_price - 106.66666666666667) < 1e-12);
  const double invalid_exit_cost[]{-1.0};
  const auto invalid_exit_fill = nikaido::backtest::record_exit_fill(
      NkbBacktestExitFillInput{
          .entry_price = 100.0,
          .exit_price = 105.0,
          .quantity = 1.0,
          .pnl_multiplier = 1.0,
          .is_long = 1,
          .remaining_position_size = 1.0,
          .closed_position_size = 0.0,
          .has_close_price = 0,
          .close_price = 0.0,
          .realized_profit_loss = 0.0,
          .gross_realized_profit_loss = 0.0,
      },
      invalid_exit_cost, 1);
  assert(!invalid_exit_fill &&
         invalid_exit_fill.error() ==
             nikaido::backtest::ExitFillAccountingError::invalid_value);

  const auto long_cash_flow = nikaido::backtest::cash_flow_amount(
      NkbBacktestCashFlowInput{0.5, 10.0, 1});
  const auto short_cash_flow = nikaido::backtest::cash_flow_amount(
      NkbBacktestCashFlowInput{0.5, 10.0, 0});
  const auto fractional_cash_flow = nikaido::backtest::cash_flow_amount(
      NkbBacktestCashFlowInput{0.1, 3.0, 1});
  assert(long_cash_flow && *long_cash_flow == 5.0);
  assert(short_cash_flow && *short_cash_flow == -5.0);
  assert(fractional_cash_flow && *fractional_cash_flow == 0.3);

  NkbBacktestCashFlowEligibilityResult cash_flow_evaluation{};
  const NkbBacktestCashFlowEligibilityInput eligible_cash_flow{
      .include_cash_flows = 1,
      .event_type = 1,
      .has_ex_date = 1,
      .ex_date_timestamp_micros = 200,
      .available_timestamp_micros = 100,
      .candle_timestamp_micros = 200,
      .status = 1,
      .already_processed = 0,
      .has_open_position = 1,
      .amount_per_unit = 0.5,
      .quantity = 10.0,
      .is_long = 0,
  };
  assert(nikaido::backtest::evaluate_cash_flow(
             eligible_cash_flow, cash_flow_evaluation) == NKB_STATUS_OK);
  assert(cash_flow_evaluation.is_eligible == 1);
  assert(cash_flow_evaluation.amount == -5.0);
  auto unrecognized_cash_flow = eligible_cash_flow;
  unrecognized_cash_flow.already_processed = 1;
  assert(nikaido::backtest::evaluate_cash_flow(
             unrecognized_cash_flow, cash_flow_evaluation) == NKB_STATUS_OK);
  assert(cash_flow_evaluation.is_eligible == 0);
  assert(cash_flow_evaluation.amount == 0.0);
  auto no_position_cash_flow = eligible_cash_flow;
  no_position_cash_flow.has_open_position = 0;
  assert(nikaido::backtest::evaluate_cash_flow(
             no_position_cash_flow, cash_flow_evaluation) == NKB_STATUS_OK);
  assert(cash_flow_evaluation.is_eligible == 1);
  assert(cash_flow_evaluation.amount == 0.0);
  auto unavailable_cash_flow = eligible_cash_flow;
  unavailable_cash_flow.available_timestamp_micros = 201;
  assert(nikaido::backtest::evaluate_cash_flow(
             unavailable_cash_flow, cash_flow_evaluation) == NKB_STATUS_OK);
  assert(cash_flow_evaluation.is_eligible == 0);

  const NkbBacktestEntryLot entry_lots[]{
      {2.0, 100.0, 0},
      {3.0, 200.0, 86'400},
  };
  const auto notional_days =
      nikaido::backtest::consume_entry_notional_days(entry_lots, 3.0, 259'200);
  assert(notional_days && notional_days->notional_days == 1'000.0);
  assert(notional_days->consumed_quantities.size() == 2);
  assert(notional_days->consumed_quantities[0] == 2.0);
  assert(notional_days->consumed_quantities[1] == 1.0);
  const auto exit_before_entry =
      nikaido::backtest::consume_entry_notional_days(entry_lots, 1.0, -1);
  assert(!exit_before_entry &&
         exit_before_entry.error() ==
             nikaido::backtest::EntryNotionalDaysError::exit_precedes_entry);
  const auto insufficient_lots =
      nikaido::backtest::consume_entry_notional_days(entry_lots, 6.0, 259'200);
  assert(!insufficient_lots && insufficient_lots.error() ==
                                   nikaido::backtest::EntryNotionalDaysError::
                                       insufficient_entry_quantity);

  double fill_quantity = 0.0;
  assert(nikaido::backtest::fill_quantity(100.0, 80.0, 20.0, 0.5, true,
                                          fill_quantity) == NKB_STATUS_OK);
  assert(fill_quantity == 20.0);
  assert(nikaido::backtest::fill_quantity(100.0, 80.0, 20.0, 0.5, false,
                                          fill_quantity) == NKB_STATUS_OK);
  assert(fill_quantity == 50.0);

  const double rates[]{2.0, 0.1, 0.5, 0.2};
  const std::int32_t methods[]{0, 1, 2, 3};
  const std::int32_t enabled[]{1, 1, 1, 1};
  const std::int32_t charge_order[]{1, 1, 1, 1};
  double costs[4]{};
  assert(nikaido::backtest::trade_costs(rates, methods, enabled, charge_order,
                                        4, 10.0, 100.0,
                                        costs) == NKB_STATUS_OK);
  assert(costs[0] == 2.0 && costs[1] == 0.1 && costs[2] == 5.0 &&
         costs[3] == 0.2);

  const double large_percentage_rate[]{2.0};
  const std::int32_t percentage_method[]{1};
  const std::int32_t large_percentage_enabled_component[]{1};
  const std::int32_t charge_once[]{1};
  double large_percentage_cost[1]{};
  assert(nikaido::backtest::trade_costs(
      large_percentage_rate, percentage_method,
      large_percentage_enabled_component,
          charge_once, 1, 0.0, 1.0e308, large_percentage_cost) ==
      NKB_STATUS_OK);
  assert(large_percentage_cost[0] == 2.0e306);

  const double transaction_rates[]{2.0, 3.0, 0.1};
  const std::int32_t transaction_methods[]{0, 0, 1};
  const std::int32_t transaction_enabled[]{1, 1, 1};
  const std::int32_t transaction_applies_to[]{0, 1, 2};
  const std::int32_t transaction_already_charged[]{0, 0, 0};
  double transaction_costs[3]{};
  std::int32_t transaction_applies[3]{};
  std::int32_t transaction_newly_charged[3]{};
  assert(nikaido::backtest::backtest_transaction_costs(
          transaction_rates, transaction_methods, transaction_enabled,
          transaction_applies_to, transaction_already_charged, 3, 0, 5.0,
          1.0, 20.0, transaction_costs, transaction_applies,
          transaction_newly_charged) == NKB_STATUS_OK);
  assert(transaction_costs[0] == 2.0 && transaction_costs[1] == 3.0 &&
      transaction_costs[2] == 0.0);
  assert(transaction_applies[0] == 1 && transaction_applies[1] == 1 &&
      transaction_applies[2] == 0);
  assert(transaction_newly_charged[0] == 1 &&
      transaction_newly_charged[1] == 1 &&
      transaction_newly_charged[2] == 0);

    const double transaction_percentage_rate[]{2.0};
    const std::int32_t transaction_percentage_method[]{1};
    const std::int32_t transaction_percentage_enabled_component[]{1};
    const std::int32_t transaction_percentage_applies[]{0};
    const std::int32_t transaction_percentage_not_charged[]{0};
    double large_transaction_cost[1]{};
    std::int32_t transaction_percentage_applies_result[1]{};
    std::int32_t transaction_percentage_newly_charged_result[1]{};
    assert(nikaido::backtest::backtest_transaction_costs(
                         transaction_percentage_rate, transaction_percentage_method,
                         transaction_percentage_enabled_component,
                         transaction_percentage_applies,
                         transaction_percentage_not_charged, 1, 0, 1.0e308, 1.0, 1.0,
                         large_transaction_cost, transaction_percentage_applies_result,
                         transaction_percentage_newly_charged_result) == NKB_STATUS_OK);
    assert(large_transaction_cost[0] == 2.0e306);
              assert(transaction_percentage_applies_result[0] == 1);
    assert(transaction_percentage_newly_charged_result[0] == 0);
    const double per_quantity_rate[]{0.5};
    const std::int32_t per_quantity_method[]{2};
    double normalized_quantity_cost[1]{};
    std::int32_t applies_result[1]{};
    std::int32_t newly_charged_result[1]{};
    assert(nikaido::backtest::backtest_transaction_costs(
                         per_quantity_rate, per_quantity_method, transaction_enabled,
                         transaction_applies_to, transaction_already_charged, 1, 0,
                         10.0, 2.0, 10.0, normalized_quantity_cost, applies_result,
                         newly_charged_result) == NKB_STATUS_OK);
    assert(normalized_quantity_cost[0] == 2.5);

  const NkbBacktestExcursionInput excursion_input{
      .is_long = 1,
      .bid_low = 98.0,
      .bid_high = 112.0,
      .ask_low = std::numeric_limits<double>::quiet_NaN(),
      .ask_high = std::numeric_limits<double>::quiet_NaN(),
      .low = 97.0,
      .high = 113.0,
      .has_adverse_extreme = 1,
      .adverse_extreme = 99.0,
      .has_favorable_extreme = 1,
      .favorable_extreme = 111.0,
      .has_observed_price = 1,
      .observed_price = 1.096751,
      .stop_loss = 1.09,
      .take_profit = 1.12,
      .has_stop_loss_distance = 1,
      .stop_loss_distance = 0.0067,
      .has_take_profit_distance = 1,
      .take_profit_distance = 0.03,
  };
  NkbBacktestExcursionResult excursion_result{};
  assert(nikaido::backtest::update_excursion_extremes(
             excursion_input, excursion_result) == NKB_STATUS_OK);
  assert(excursion_result.update_adverse == 1 &&
         excursion_result.adverse_price == 98.0 &&
         excursion_result.adverse_source == 2);
  assert(excursion_result.update_favorable == 1 &&
         excursion_result.favorable_price == 112.0 &&
         excursion_result.favorable_source == 3);
    assert(excursion_result.update_stop_loss == 0);
    assert(excursion_result.update_take_profit == 1);
    assert(excursion_result.take_profit_distance == 0.023249);

  const std::int32_t holding_method[]{3};
  const std::int32_t enabled_component[]{1};
  const std::int32_t applies_to_both[]{0};
  const std::int32_t not_charged[]{0};
  double unused_cost[1]{};
  std::int32_t unused_flag[1]{};
  assert(nikaido::backtest::backtest_transaction_costs(
          transaction_rates, holding_method, enabled_component,
      applies_to_both, not_charged, 1, 0, 5.0, 1.0, 20.0, unused_cost,
          unused_flag, unused_flag) == NKB_STATUS_INVALID_VALUE);

  const NkbPortfolioSortEvent events[]{
      {20260101120000, 1, 1, 0, 0, 0},
      {20260101120000, 0, 2, 1, 1, 0},
      {20260101120000, 0, 1, 2, 0, 1},
  };
  std::uint64_t sorted[3]{};
  assert(nikaido::backtest::sort_portfolio_events(events, 3, sorted, true) ==
         NKB_STATUS_OK);
  assert(sorted[0] == 1 && sorted[1] == 0 && sorted[2] == 2);

  const NkbCandle candle{
      100.0, 110.0, 90.0,  105.0, 99.5,  109.5, 89.5,
      104.5, 100.5, 110.5, 90.5,  105.5, 70.0,  1,
  };
  NkbIntrabarPoint intrabar_points[7]{};
  assert(nikaido::backtest::build_intrabar(&candle, 1, intrabar_points, 7) ==
         NKB_STATUS_OK);
  assert(intrabar_points[0].phase == NKB_PHASE_OPEN);
  assert(intrabar_points[3].mid == 100.0);
  assert(std::abs(intrabar_points[3].cumulative_volume - 40.0) < 1e-12);

  const auto long_stop =
      nikaido::backtest::resolve_exit(input(98.0, 97.0, 99.0, 1, 98.0, 104.0));
  assert(long_stop);
  assert(long_stop->reason == static_cast<int>(ExitReason::stop_loss));
  assert(long_stop->price == 98.0);
  assert(long_stop->price_source == static_cast<int>(PriceSource::stop_loss));

  const auto short_target =
      nikaido::backtest::resolve_exit(input(95.0, 94.0, 96.0, 2, 102.0, 96.0));
  assert(short_target);
  assert(short_target->reason == static_cast<int>(ExitReason::take_profit));
  assert(short_target->price == 96.0);

  const auto quote_fallback = nikaido::backtest::resolve_exit(
      input(103.0, missing, 103.5, 1, 98.0, 104.0));
  assert(quote_fallback);
  assert(quote_fallback->reason == static_cast<int>(ExitReason::none));
  assert(quote_fallback->price == 103.0);
  assert(quote_fallback->price_source == static_cast<int>(PriceSource::mid));

  const auto requested_market = nikaido::backtest::resolve_exit(
      input(103.0, 102.0, 104.0, 1, 98.0, 104.0,
            nikaido::backtest::ExitRequest::market));
  assert(requested_market);
  assert(requested_market->reason == static_cast<int>(ExitReason::market));
  assert(requested_market->price == 102.0);
  assert(requested_market->price_source == static_cast<int>(PriceSource::bid));

  const auto no_usable_price = nikaido::backtest::resolve_exit(
      input(missing, missing, missing, 1, 98.0, 104.0));
  assert(no_usable_price);
  assert(no_usable_price->reason == static_cast<int>(ExitReason::none));
  assert(no_usable_price->has_price == 0);

  const auto strategy_close = nikaido::backtest::resolve_order_exit(
      input(103.0, 102.0, 104.0, 1, 98.0, 104.0), 1, 1);
  assert(strategy_close);
  assert(strategy_close->reason == static_cast<int>(ExitReason::market));
  assert(strategy_close->price == 102.0);
  assert(strategy_close->price_source == static_cast<int>(PriceSource::bid));

    const auto stop_before_strategy_close =
            nikaido::backtest::resolve_order_exit(
                    input(97.0, 96.0, 98.0, 1, 98.0, 104.0), 1, 1);
    assert(stop_before_strategy_close);
    assert(stop_before_strategy_close->reason ==
                 static_cast<int>(ExitReason::stop_loss));
    assert(stop_before_strategy_close->price == 98.0);

  const auto pending_market = nikaido::backtest::resolve_order_exit(
    input(98.0, 97.0, 99.0, 1, 98.0, 104.0,
        nikaido::backtest::ExitRequest::market),
    1, 1);
  assert(pending_market);
  assert(pending_market->reason == static_cast<int>(ExitReason::market));

  const auto no_position_exit = nikaido::backtest::resolve_order_exit(
      input(103.0, 102.0, 104.0, 1, 98.0, 104.0), 0, 0);
  assert(no_position_exit);
  assert(no_position_exit->reason == static_cast<int>(ExitReason::none));
  assert(no_position_exit->has_price == 0);

    const auto invalid_inactive_exit = nikaido::backtest::resolve_order_exit(
            input(103.0, 102.0, 104.0, 0, 98.0, 104.0), 0, 0);
    assert(!invalid_inactive_exit);
    assert(invalid_inactive_exit.error() ==
                 nikaido::backtest::OrderExecutionError::invalid_argument);

  const auto improved_buy_limit = nikaido::backtest::resolve_limit_entry(
      NkbBacktestLimitEntryInput{1, 97.0, 99.0, 1, 1});
  assert(improved_buy_limit && improved_buy_limit->has_fill == 1 &&
         improved_buy_limit->reference_price == 97.0);
  const auto intrabar_buy_limit = nikaido::backtest::resolve_limit_entry(
      NkbBacktestLimitEntryInput{1, 98.0, 99.0, 1, 0});
  assert(intrabar_buy_limit && intrabar_buy_limit->reference_price == 99.0);
  const auto missed_buy_limit = nikaido::backtest::resolve_limit_entry(
      NkbBacktestLimitEntryInput{1, 101.0, 99.0, 1, 1});
  assert(missed_buy_limit && missed_buy_limit->has_fill == 0);
  const auto improved_sell_limit = nikaido::backtest::resolve_limit_entry(
      NkbBacktestLimitEntryInput{1, 103.0, 101.0, 0, 1});
  assert(improved_sell_limit && improved_sell_limit->reference_price == 103.0);
  const auto capped_buy_execution = nikaido::backtest::limit_execution_price(
      NkbBacktestLimitExecutionInput{102.0, 99.0, 1});
  const auto capped_sell_execution = nikaido::backtest::limit_execution_price(
      NkbBacktestLimitExecutionInput{98.0, 99.0, 0});
  assert(capped_buy_execution && capped_buy_execution->price == 99.0);
  assert(capped_sell_execution && capped_sell_execution->price == 99.0);

  double generic_prices[7]{};
  double bid_prices[7]{};
  double ask_prices[7]{};
  generic_prices[2] = 100.0;
  bid_prices[2] = 99.5;
  ask_prices[2] = 100.5;
  const auto observed_bid = nikaido::backtest::observe_intrabar_price(
      2, 0, generic_prices, bid_prices, ask_prices);
  assert(observed_bid && observed_bid->has_price == 1 &&
         observed_bid->price == 99.5 && observed_bid->source == 9);
  bid_prices[2] = std::numeric_limits<double>::quiet_NaN();
  const auto observed_fallback = nikaido::backtest::observe_intrabar_price(
      2, 0, generic_prices, bid_prices, ask_prices);
  assert(observed_fallback && observed_fallback->has_price == 1 &&
         observed_fallback->price == 100.0 && observed_fallback->source == 2);

  const auto invalid = nikaido::backtest::resolve_exit(
      input(100.0, 99.0, 101.0, 0, 98.0, 104.0));
  assert(!invalid);

  const NkbBacktestEntryInput entry_input{
      .strategy_quantity = 1.19,
      .quantity_step = 0.25,
      .minimum_quantity = 0.5,
      .position_multiplier = 2.0,
      .pnl_per_price_unit = 4.0,
      .requested_entry_price = 101.0,
      .stop_loss = 99.0,
  };
  const auto prepared = nikaido::backtest::prepare_entry(entry_input);
  assert(prepared);
  assert(prepared->rejection_reason == 0);
  assert(prepared->strategy_quantity == 1.0);
  assert(prepared->requested_position_size == 2.0);
  assert(prepared->pnl_multiplier == 2.0);
  assert(prepared->requested_risk_amount == 8.0);

  const auto below_minimum =
      nikaido::backtest::prepare_entry(NkbBacktestEntryInput{
          .strategy_quantity = 0.4,
          .quantity_step = 0.25,
          .minimum_quantity = 0.5,
          .position_multiplier = 1.0,
          .pnl_per_price_unit = 1.0,
          .requested_entry_price = 101.0,
          .stop_loss = 99.0,
      });
  assert(below_minimum);
  assert(below_minimum->rejection_reason == 1);
  assert(below_minimum->strategy_quantity == 0.25);

  const auto invalid_step =
      nikaido::backtest::prepare_entry(NkbBacktestEntryInput{
          .strategy_quantity = 1.0,
          .quantity_step = 1.0e-12,
          .minimum_quantity = 1.0e-8,
          .position_multiplier = 1.0,
          .pnl_per_price_unit = 1.0,
          .requested_entry_price = 101.0,
          .stop_loss = 99.0,
      });
  assert(!invalid_step);

  const auto margin_pass =
      nikaido::backtest::check_initial_margin(NkbBacktestMarginInput{
          .position_size = prepared->requested_position_size,
          .entry_price = 102.0,
          .initial_margin_rate = 10.0,
          .available_capital = 25.0,
      });
  assert(margin_pass);
  assert(margin_pass->has_sufficient_capital == 1);
  assert(std::abs(margin_pass->required_initial_margin - 20.4) < 1.0e-12);

  const auto margin_reject =
      nikaido::backtest::check_initial_margin(NkbBacktestMarginInput{
          .position_size = prepared->requested_position_size,
          .entry_price = 102.0,
          .initial_margin_rate = 10.0,
          .available_capital = 20.0,
      });
  assert(margin_reject);
  assert(margin_reject->has_sufficient_capital == 0);
  assert(std::abs(margin_reject->required_initial_margin - 20.4) < 1.0e-12);

  return 0;
}
