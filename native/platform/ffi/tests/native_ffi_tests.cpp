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
  assert(nkb_abi_version() == 10);
  assert(nkb_build_intrabar(&candle, 1, points.data(), points.size()) ==
         NKB_STATUS_OK);
  assert(points[0].phase == NKB_PHASE_OPEN);
  assert(points[1].phase == NKB_PHASE_LOW);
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
