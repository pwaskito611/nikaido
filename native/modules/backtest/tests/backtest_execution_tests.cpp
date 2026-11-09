#include "modules/backtest/Process/CandleCapacity.hpp"
#include "modules/backtest/Process/DynamicSlippage.hpp"
#include "modules/backtest/Process/EntryPreparation.hpp"
#include "modules/backtest/Process/IntrabarSimulation.hpp"
#include "modules/backtest/Process/OrderExecution.hpp"
#include "modules/backtest/Process/PartialFill.hpp"
#include "modules/backtest/Process/PortfolioEventOrdering.hpp"
#include "modules/backtest/Process/RealizedProfitLoss.hpp"
#include "modules/backtest/Process/SlippagePrice.hpp"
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
