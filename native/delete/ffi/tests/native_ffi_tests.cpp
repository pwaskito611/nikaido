#include "main.hpp"
#include "nikaido_native.h"
#include "shared/numerical/fixed_point.hpp"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

int main() {
  using nikaido::backtest::FixedPointError;
  using nikaido::backtest::Money;
  using nikaido::backtest::Price;
  using nikaido::backtest::Quantity;

  const auto price = Price::from_decimal("123.000000005");
  const auto quantity = Quantity::from_decimal("2.5");
  assert(price && price->to_string() == "123.00000001");
  assert(quantity && quantity->to_string() == "2.5");

  const auto notional = nikaido::backtest::multiply(*price, *quantity);
  assert(notional && notional->to_string() == "307.50000003");
  const auto recovered_quantity = nikaido::backtest::divide(*notional, *price);
  assert(recovered_quantity && recovered_quantity->to_string() == "2.5");

  const auto positive_half = nikaido::backtest::multiply(
      Price::from_raw(1),
      Quantity::from_raw(nikaido::backtest::fixed_point_scale / 2));
  const auto negative_half = nikaido::backtest::multiply(
      Price::from_raw(-1),
      Quantity::from_raw(nikaido::backtest::fixed_point_scale / 2));
  assert(positive_half && positive_half->raw() == 1);
  assert(negative_half && negative_half->raw() == -1);
  const auto extra_precision = Price::from_decimal("1.000000000");
  assert(extra_precision &&
         extra_precision->raw() == nikaido::backtest::fixed_point_scale);
  const auto minimum_money =
      Money::from_raw(std::numeric_limits<std::int64_t>::min());
  assert(minimum_money.to_string() == "-92233720368.54775808");
  const auto parsed_minimum = Money::from_decimal("-92233720368.54775808");
  assert(parsed_minimum &&
         parsed_minimum->raw() == std::numeric_limits<std::int64_t>::min());
  const auto rounded_division =
      nikaido::backtest::divide(Money::from_raw(1), Price::from_raw(2));
  const auto rounded_negative_division =
      nikaido::backtest::divide(Money::from_raw(-1), Price::from_raw(2));
  assert(rounded_division &&
         rounded_division->raw() == nikaido::backtest::fixed_point_scale / 2);
  assert(rounded_negative_division &&
         rounded_negative_division->raw() ==
             -(nikaido::backtest::fixed_point_scale / 2));

  const auto invalid_decimal = Price::from_decimal("1.2.3");
  assert(!invalid_decimal &&
         invalid_decimal.error() == FixedPointError::invalid_decimal);
  const auto decimal_overflow = Money::from_decimal("92233720368.54775808");
  assert(!decimal_overflow &&
         decimal_overflow.error() == FixedPointError::overflow);
  const auto overflow = nikaido::backtest::add(
      Money::from_raw(std::numeric_limits<std::int64_t>::max()),
      Money::from_raw(1));
  assert(!overflow && overflow.error() == FixedPointError::overflow);
  const auto division_by_zero =
      nikaido::backtest::divide(Money::from_raw(1), Price::from_raw(0));
  assert(!division_by_zero &&
         division_by_zero.error() == FixedPointError::division_by_zero);

  const auto missing = std::numeric_limits<double>::quiet_NaN();
  const NkbCandle candle{
      100.0, 110.0, 90.0,  105.0, 99.5,  109.5, 89.5,
      104.5, 100.5, 110.5, 90.5,  105.5, 70.0,  1,
  };
  std::vector<NkbIntrabarPoint> points(7);
       assert(nkb_abi_version() == 35);
  assert(nkb_build_intrabar(&candle, 1, points.data(), points.size()) ==
         NKB_STATUS_OK);
  assert(points[0].phase == NKB_PHASE_OPEN);
  assert(points[1].phase == NKB_PHASE_LOW);

  NkbBacktestInputCandle batch_candle{};
  batch_candle.candle = candle;
  std::snprintf(batch_candle.timestamp, sizeof(batch_candle.timestamp),
                "2026-10-10 10:00:00.000000");
  NkbStrategyDecision prepared_decisions[7]{};
  NkbStrategyState batch_state{};
  nkb_strategy_state_init(&batch_state);
  assert(nkb_backtest_prepare_strategy(&batch_state, 0, nullptr, &batch_candle,
                                       1, 10000.0, 1.0, prepared_decisions, 7) ==
         NKB_STATUS_OK);
  for (std::size_t index = 0; index < 7; ++index) {
    assert(prepared_decisions[index].signal == 0);
  }

  const NkbBacktestLimitEntryInput limit_input{1, 97.0, 99.0, 1, 1};
  NkbBacktestLimitEntryResult limit_result{};
  assert(nkb_backtest_resolve_limit_entry(&limit_input, &limit_result) ==
         NKB_STATUS_OK);
  assert(limit_result.has_fill == 1 && limit_result.reference_price == 97.0);

       const NkbBacktestLimitExecutionInput limit_execution_input{102.0, 99.0, 1};
       NkbBacktestLimitExecutionResult limit_execution_result{};
       assert(nkb_backtest_limit_execution_price(&limit_execution_input,
                                                                                                                                                           &limit_execution_result) ==
                             NKB_STATUS_OK);
       assert(limit_execution_result.price == 99.0);

       const NkbBacktestRandomSlippageInput random_slippage_input{
                     1.0, 3.0, 1.0, 1.0, 0.25, 0.0, 0,
       };
       double random_slippage_pips = 0.0;
       assert(nkb_backtest_sample_random_slippage(&random_slippage_input,
                                                                                                                                                          &random_slippage_pips) ==
                             NKB_STATUS_OK);
       assert(random_slippage_pips == 1.5);

       double generic_prices[7]{};
       double bid_prices[7]{};
       double ask_prices[7]{};
       generic_prices[2] = 100.0;
       bid_prices[2] = 99.5;
       ask_prices[2] = 100.5;
  NkbBacktestObservedPriceResult observed_price_result{};
       assert(nkb_backtest_observe_intrabar_price(
                                           2, 0, generic_prices, bid_prices, ask_prices,
                                           &observed_price_result) == NKB_STATUS_OK);
  assert(observed_price_result.has_price == 1 &&
         observed_price_result.price == 99.5 &&
         observed_price_result.source == 9);

  const NkbBacktestExcursionInput excursion_input{
      1, 98.0, 112.0,
      std::numeric_limits<double>::quiet_NaN(),
      std::numeric_limits<double>::quiet_NaN(),
         97.0, 113.0, 1, 99.0, 1, 111.0,
         1, 1.096751, 1.09, 1.12, 1, 0.0067, 1, 0.03,
  };
  NkbBacktestExcursionResult excursion_result{};
  assert(nkb_backtest_update_excursion_extremes(&excursion_input,
                                                &excursion_result) ==
         NKB_STATUS_OK);
  assert(excursion_result.update_adverse == 1 &&
         excursion_result.adverse_price == 98.0);
  assert(excursion_result.update_favorable == 1 &&
         excursion_result.favorable_price == 112.0);
  assert(excursion_result.update_stop_loss == 0 &&
         excursion_result.update_take_profit == 1);
  assert(excursion_result.take_profit_distance == 0.023249);
  assert(points[3].mid == 100.0);
  assert(std::abs(points[3].cumulative_volume - 40.0) < 1e-12);
  assert(points[6].phase == NKB_PHASE_CLOSE);

  const double pnl[]{10.0, -105.0};
  NkbMonteCarloResult simulations[2]{};
  assert(nkb_monte_carlo(pnl, nullptr, 2, 2, 2, NKB_MONTE_CARLO_SHUFFLE,
                         NKB_MONTE_CARLO_FIXED_PL, 100.0, 43,
                         simulations) == NKB_STATUS_OK);
  assert(simulations[0].final_equity == 5.0 ||
         simulations[0].final_equity == 0.0);

  double fill = 0.0;
  assert(nkb_fill_quantity(100.0, 80.0, 20.0, 0.5, 1, &fill) == NKB_STATUS_OK);
  assert(fill == 20.0);
  assert(nkb_fill_quantity(100.0, 80.0, 20.0, 0.5, 0, &fill) == NKB_STATUS_OK);
  assert(fill == 50.0);

  double candle_capacity = 0.0;
  assert(nkb_backtest_candle_capacity(1, 100.0, 1, 0.25, &candle_capacity) ==
         NKB_STATUS_OK);
  assert(candle_capacity == 25.0);
  assert(nkb_backtest_candle_capacity(0, missing, 2, 0.25, &candle_capacity) ==
         NKB_STATUS_OK);
  assert(candle_capacity == 0.0);
  assert(nkb_backtest_candle_capacity(1, 100.0, 2, 0.25, &candle_capacity) ==
         NKB_STATUS_UNSUPPORTED_VALUE);
  assert(nkb_backtest_candle_capacity(1, missing, 1, 0.25, &candle_capacity) ==
         NKB_STATUS_INVALID_VALUE);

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
  double dynamic_slippage = 0.0;
  assert(nkb_backtest_dynamic_slippage(&dynamic_slippage_input,
                                       &dynamic_slippage) == NKB_STATUS_OK);
  assert(dynamic_slippage == 12.0);
  auto invalid_dynamic_slippage = dynamic_slippage_input;
  invalid_dynamic_slippage.volume_type = 2;
  assert(nkb_backtest_dynamic_slippage(&invalid_dynamic_slippage,
                                       &dynamic_slippage) ==
         NKB_STATUS_UNSUPPORTED_VALUE);
  invalid_dynamic_slippage = dynamic_slippage_input;
  invalid_dynamic_slippage.source_high = 1.0;
  assert(nkb_backtest_dynamic_slippage(&invalid_dynamic_slippage,
                                       &dynamic_slippage) ==
         NKB_STATUS_INVALID_CANDLE_RANGE);

  const NkbBacktestSlippageInput slippage_input{1.1, 2.0, 0.0001, 1};
  double execution_price = 0.0;
  assert(nkb_backtest_apply_slippage(&slippage_input, &execution_price) ==
         NKB_STATUS_OK);
  assert(execution_price == 1.1002);
  const NkbBacktestSlippageInput invalid_slippage_input{0.0001, 2.0, 0.0001, 0};
  assert(
      nkb_backtest_apply_slippage(&invalid_slippage_input, &execution_price) ==
      NKB_STATUS_INVALID_EXECUTION_PRICE);

  const NkbBacktestProfitLossInput profit_loss_input{100.0, 95.0, 2.0, 3.0, 0};
  double realized_profit_loss = 0.0;
  assert(nkb_backtest_realized_profit_loss(
             &profit_loss_input, &realized_profit_loss) == NKB_STATUS_OK);
  assert(realized_profit_loss == 30.0);
  const NkbBacktestProfitLossInput invalid_profit_loss_input{100.0, 105.0, -2.0,
                                                             3.0, 1};
  assert(nkb_backtest_realized_profit_loss(&invalid_profit_loss_input,
                                           &realized_profit_loss) ==
         NKB_STATUS_INVALID_VALUE);

       const NkbBacktestEntryFillInput entry_fill_input{
                     101.0, 1.0, 1.0, 1.0, 1.0, 103.0, 90.0, 2.0,
       };
  NkbBacktestEntryFillResult entry_fill_result{};
  assert(nkb_backtest_record_entry_fill(&entry_fill_input,
                                        &entry_fill_result) == NKB_STATUS_OK);
  assert(entry_fill_result.entry_price == 102.0);
  assert(entry_fill_result.position_size == 2.0);
  assert(entry_fill_result.risk_amount == 48.0);
  assert(entry_fill_result.remaining_entry_quantity == 0.0);
       assert(entry_fill_result.remaining_position_size == 2.0);
       assert(entry_fill_result.fill_ratio == 1.0);
       assert(entry_fill_result.is_filled == 1);

  const NkbBacktestExitFillInput exit_fill_input{
      100.0, 105.0, 2.0, 3.0, 1, 5.0, 0.0, 0, 0.0, 10.0, 20.0};
  const double exit_costs[]{1.25, 0.75};
  NkbBacktestExitFillResult exit_fill_result{};
  assert(nkb_backtest_record_exit_fill(&exit_fill_input, exit_costs, 2,
                                       &exit_fill_result) == NKB_STATUS_OK);
  assert(exit_fill_result.gross_profit_loss == 30.0);
  assert(exit_fill_result.net_profit_loss == 28.0);
  assert(exit_fill_result.realized_profit_loss == 38.0);
  assert(exit_fill_result.gross_realized_profit_loss == 50.0);
  assert(exit_fill_result.total_costs == 2.0);
  assert(exit_fill_result.remaining_position_size == 3.0);
  assert(exit_fill_result.closed_position_size == 2.0);
  assert(exit_fill_result.close_price == 105.0);

  const double capital_adjustments[]{0.3, -0.1, -0.2};
  double updated_capital = 0.0;
  assert(nkb_backtest_apply_capital_adjustments(10'000.0, capital_adjustments,
                                                3, &updated_capital) ==
         NKB_STATUS_OK);
  assert(updated_capital == 10'000.0);
  assert(nkb_backtest_apply_capital_adjustments(10'000.0, nullptr, 1,
                                                &updated_capital) ==
         NKB_STATUS_INVALID_ARGUMENT);
  const double current_trade_cost_totals[]{10.0, 0.1, 0.0};
  const double additional_trade_costs[]{2.5, 0.2, 0.0};
  double updated_trade_cost_totals[3]{};
  assert(nkb_backtest_accumulate_cost_totals(
             current_trade_cost_totals, additional_trade_costs, 3,
             updated_trade_cost_totals) == NKB_STATUS_OK);
  assert(updated_trade_cost_totals[0] == 12.5);
  assert(updated_trade_cost_totals[1] == 0.3);
  assert(updated_trade_cost_totals[2] == 0.0);
  const double invalid_trade_costs[]{-1.0, 0.0, 0.0};
  assert(nkb_backtest_accumulate_cost_totals(
             current_trade_cost_totals, invalid_trade_costs, 3,
             updated_trade_cost_totals) == NKB_STATUS_INVALID_VALUE);
  const double invalid_exit_costs[]{-1.0};
  assert(nkb_backtest_record_exit_fill(&exit_fill_input, invalid_exit_costs, 1,
                                       &exit_fill_result) ==
         NKB_STATUS_INVALID_VALUE);

  const NkbBacktestCashFlowInput cash_flow_input{0.1, 3.0, 0};
  double cash_flow_amount = 0.0;
  assert(nkb_backtest_cash_flow_amount(&cash_flow_input, &cash_flow_amount) ==
         NKB_STATUS_OK);
  assert(cash_flow_amount == -0.3);
  const NkbBacktestCashFlowEligibilityInput eligibility_input{
      1, 1, 1, 2'000'000, 1'000'000, 2'000'000, 2, 0, 1, 0.5, 10.0, 1};
  NkbBacktestCashFlowEligibilityResult eligibility_output{};
  assert(nkb_backtest_evaluate_cash_flow(&eligibility_input,
                                         &eligibility_output) == NKB_STATUS_OK);
  assert(eligibility_output.is_eligible == 1);
  assert(eligibility_output.amount == 5.0);

  const NkbBacktestEntryLot entry_lots[]{
      {2.0, 100.0, 0},
      {3.0, 200.0, 86'400},
  };
  double notional_days = 0.0;
  double consumed_quantities[2]{};
  NkbBacktestEntryLot remaining_entry_lots[2]{};
  assert(nkb_backtest_consume_entry_notional_days(
             entry_lots, 2, 3.0, 259'200, &notional_days, consumed_quantities,
             remaining_entry_lots) == NKB_STATUS_OK);
  assert(notional_days == 1'000.0);
  assert(consumed_quantities[0] == 2.0 && consumed_quantities[1] == 1.0);
  assert(remaining_entry_lots[0].quantity == 0.0);
  assert(remaining_entry_lots[1].quantity == 2.0);
  assert(remaining_entry_lots[1].price == 200.0);
  assert(remaining_entry_lots[1].timestamp == 86'400);

  const double rates[]{2.0, 0.1, 0.5, 0.2};
  const std::int32_t methods[]{0, 1, 2, 3};
  const std::int32_t enabled[]{1, 1, 1, 1};
  const std::int32_t charge_order[]{1, 1, 1, 1};
  double costs[4]{};
  assert(nkb_trade_costs(rates, methods, enabled, charge_order, 4, 10.0, 100.0,
                         costs) == NKB_STATUS_OK);
  assert(costs[0] == 2.0);
  assert(costs[1] == 0.1);
  assert(costs[2] == 5.0);
  assert(costs[3] == 0.2);
  const std::int32_t disabled[]{1, 0, 1, 1};
  assert(nkb_trade_costs(rates, methods, disabled, charge_order, 4, 10.0, 100.0,
                         costs) == NKB_STATUS_OK);
  assert(costs[1] == 0.0);

  const NkbPortfolioSortEvent events[]{
      {20260101120000, 1, 1, 0, 0, 0},
      {20260101120000, 0, 2, 1, 1, 0},
      {20260101120000, 0, 1, 2, 0, 1},
  };
  std::uint64_t sorted[3]{};
  assert(nkb_sort_portfolio_events(events, 3, sorted, 1) == NKB_STATUS_OK);
  assert(sorted[0] == 1);
  assert(sorted[1] == 0);
  assert(sorted[2] == 2);

  const NkbCandle invalid{
      missing, missing, missing, missing, missing, missing, missing,
      missing, missing, missing, missing, missing, missing, 0,
  };
  assert(nkb_build_intrabar(&invalid, 1, points.data(), points.size()) ==
         NKB_STATUS_INVALID_VALUE);

  constexpr std::uint64_t batch_candle_count = 2049;
  constexpr std::uint64_t batch_event_count = batch_candle_count * 7;
  constexpr std::uint64_t strategy_batch_size = 2048;
  std::vector<NkbBacktestInputCandle> batch_inputs(batch_candle_count);
  std::vector<NkbCandle> batch_candles(batch_candle_count);
  for (std::uint64_t index = 0; index < batch_candle_count; ++index) {
    const auto close = 100.0 + static_cast<double>(index) * 0.01;
    const auto open = close - 0.005;
    const auto high = close + 0.5;
    const auto low = open - 0.5;
    const NkbCandle current{
        open, high, low, close,
        open - 0.1, high - 0.1, low - 0.1, close - 0.1,
        open + 0.1, high + 0.1, low + 0.1, close + 0.1,
        70.0, 1,
    };
    batch_inputs[index].candle = current;
    batch_candles[index] = current;
    const auto minute = index;
    const auto day = 1 + minute / (24 * 60);
    const auto hour = (minute / 60) % 24;
    const auto minute_of_hour = minute % 60;
    std::snprintf(batch_inputs[index].timestamp,
                  sizeof(batch_inputs[index].timestamp),
                  "2026-10-%02llu %02llu:%02llu:00.000000",
                  static_cast<unsigned long long>(day),
                  static_cast<unsigned long long>(hour),
                  static_cast<unsigned long long>(minute_of_hour));
  }

  std::vector<NkbIntrabarPoint> batch_points(batch_event_count);
  assert(nkb_build_intrabar(batch_candles.data(), batch_candle_count,
                            batch_points.data(), batch_event_count) ==
         NKB_STATUS_OK);
  std::vector<NkbStrategyDecision> expected_batch_decisions(batch_event_count);
  NkbStrategyState expected_batch_state{};
  nkb_strategy_state_init(&expected_batch_state);
  for (std::uint64_t candle_index = 0; candle_index < batch_candle_count;
       ++candle_index) {
    const auto has_previous = candle_index > 0 ? 1 : 0;
    const auto *previous =
        has_previous != 0 ? &batch_candles[candle_index - 1] : nullptr;
    for (std::uint64_t phase_index = 0; phase_index < 7; ++phase_index) {
      const auto event_index = candle_index * 7 + phase_index;
      assert(nkb_strategy_step(
                 &expected_batch_state, batch_points[event_index].phase,
                 batch_inputs[candle_index].timestamp,
                 batch_points[event_index].mid, batch_points[event_index].bid,
                 batch_points[event_index].ask, has_previous,
                 previous == nullptr ? 0.0 : previous->low,
                 previous == nullptr ? 0.0 : previous->high,
                 previous == nullptr ? 0.0 : previous->bid_low,
                 previous == nullptr ? 0.0 : previous->ask_high, nullptr, 0,
                 10000.0, 1.0, &expected_batch_decisions[event_index]) ==
             NKB_STATUS_OK);
    }
  }

  std::vector<NkbStrategyDecision> prepared_batch(batch_event_count);
  NkbStrategyState prepared_batch_state{};
  nkb_strategy_state_init(&prepared_batch_state);
  const auto first_batch_event_count = strategy_batch_size * 7;
  assert(nkb_backtest_prepare_strategy(
             &prepared_batch_state, 0, nullptr, batch_inputs.data(),
             strategy_batch_size, 10000.0, 1.0, prepared_batch.data(),
             first_batch_event_count) == NKB_STATUS_OK);
  assert(nkb_backtest_prepare_strategy(
             &prepared_batch_state, 1,
             &batch_inputs[strategy_batch_size - 1].candle,
             &batch_inputs[strategy_batch_size], 1, 10000.0, 1.0,
             prepared_batch.data() + first_batch_event_count, 7) ==
         NKB_STATUS_OK);
  for (std::uint64_t event_index = 0; event_index < batch_event_count;
       ++event_index) {
    const auto &actual = prepared_batch[event_index];
    const auto &expected = expected_batch_decisions[event_index];
    assert(actual.signal == expected.signal);
    assert(actual.has_stop_loss == expected.has_stop_loss);
    assert(actual.stop_loss == expected.stop_loss);
    assert(actual.has_take_profit == expected.has_take_profit);
    assert(actual.take_profit == expected.take_profit);
    assert(actual.has_quantity == expected.has_quantity);
    assert(actual.quantity == expected.quantity);
  }

  NkbStrategyState strategy_state{};
  nkb_strategy_state_init(&strategy_state);
  NkbStrategyDecision strategy_decision{};
  double previous_low = missing;
  double previous_high = missing;
  for (std::int32_t index = 0; index < 202; ++index) {
    const auto close =
        index < 200 ? 120.0 - static_cast<double>(index) * 0.1 : 130.0;
    const auto open = close;
    const auto low = index == 200 ? 129.0 : close - 1.0;
    const auto high = close + 1.0;
    char timestamp[32]{};
    std::snprintf(timestamp, sizeof(timestamp),
                  "2026-01-01 00:%02d:%02d.000000", index / 60, index % 60);
    assert(nkb_strategy_step(&strategy_state, NKB_PHASE_OPEN, timestamp, open,
                             open, open, index > 0, previous_low, previous_high,
                             previous_low, previous_high, nullptr, 0, 10000.0,
                             1.0, &strategy_decision) == NKB_STATUS_OK);
    if (index == 201) {
      assert(strategy_decision.signal == 1);
      assert(strategy_decision.has_stop_loss == 1);
      assert(strategy_decision.stop_loss ==
             129 * nikaido::backtest::fixed_point_scale);
      assert(strategy_decision.has_take_profit == 1);
      assert(strategy_decision.take_profit ==
             132 * nikaido::backtest::fixed_point_scale);
      assert(strategy_decision.has_quantity == 1);
      assert(strategy_decision.quantity ==
             100 * nikaido::backtest::fixed_point_scale);
    }
    assert(nkb_strategy_step(&strategy_state, NKB_PHASE_CLOSE, timestamp, close,
                             close, close, index > 0, low, high, low, high,
                             nullptr, 0, 10000.0, 1.0,
                             &strategy_decision) == NKB_STATUS_OK);
    previous_low = low;
    previous_high = high;
  }

  nikaido::strategy::StrategyMarketEvent strategy_close{
      nikaido::strategy::IntrabarPhase::close,
      "2026-01-01 00:00:00.000000",
      130.0,
      missing,
      missing,
      std::nullopt,
      {},
  };
  for (std::int32_t index = 0; index < 200; ++index) {
    strategy_close.previous_closes.push_back(120.0 -
                                             static_cast<double>(index) * 0.1);
  }
  const auto close_result =
      nikaido::strategy::main(strategy_close, {10000.0, 1.0}, std::nullopt);
  assert(close_result.has_value());
  assert(close_result->state.pending_signal ==
         nikaido::strategy::StrategySignal::long_position);

  nikaido::strategy::StrategyMarketEvent strategy_open{
      nikaido::strategy::IntrabarPhase::open,
      "2026-01-01 00:01:00.000000",
      130.0,
      130.0,
      130.0,
      nikaido::strategy::PreviousCandle{129.0, 131.0, 129.0, 131.0},
      {},
  };
  const auto open_result = nikaido::strategy::main(
      strategy_open, {10000.0, 1.0}, close_result->state);
  assert(open_result.has_value());
  assert(open_result->decision.signal ==
         nikaido::strategy::StrategySignal::long_position);
  assert(open_result->decision.stop_loss ==
         129 * nikaido::backtest::fixed_point_scale);
  assert(open_result->decision.take_profit ==
         132 * nikaido::backtest::fixed_point_scale);
  assert(open_result->decision.quantity ==
         100 * nikaido::backtest::fixed_point_scale);

  return 0;
}
