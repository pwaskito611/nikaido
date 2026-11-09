<?php

declare(strict_types=1);

namespace Tests\Unit\Platform\Native;

use App\Feature\Backtest\Config\TradeCostComponentConfig;
use App\Feature\Backtest\Data\MarketTypeBacktests\PortfolioCapitalEvent;
use App\Feature\Backtest\Process\BuildIntrabarSimulationEventsProcess;
use App\Feature\Evaluation\Config\MonteCarloSimulationConfig;
use App\Feature\Evaluation\Data\MonteCarloTrade;
use App\Feature\Evaluation\Process\MonteCarloSimulationProcess;
use App\Feature\MarketPrice\Model\MarketPrice;
use App\Platform\Native\NativeKernel;
use Exact\Collection\Vec;
use Exact\Type\Option\Option;
use Nikaido\Strategy\Enums\StrategySignal;
use Tests\TestCase;

class NativeKernelTest extends TestCase
{
    protected function setUp(): void
    {
        parent::setUp();

        (new NativeKernel)->assertAvailable();
    }

    public function test_intrabar_events_are_generated_by_the_native_kernel(): void
    {
        $candles = Vec::of(new MarketPrice([
            'price_date' => '2026-10-10 10:00:00',
            'open' => '100.000000',
            'high' => '110.000000',
            'low' => '90.000000',
            'close' => '105.000000',
            'bid_open' => '99.500000',
            'bid_high' => '109.500000',
            'bid_low' => '89.500000',
            'bid_close' => '104.500000',
            'ask_open' => '100.500000',
            'ask_high' => '110.500000',
            'ask_low' => '90.500000',
            'ask_close' => '105.500000',
            'volume' => '70.00000000',
            'volume_type' => 'traded',
        ]));
        $process = new BuildIntrabarSimulationEventsProcess(new NativeKernel);
        $events = iterator_to_array($process->execute($candles), false);

        $this->assertSame(
            ['open', 'low', 'mid_low', 'midpoint', 'mid_high', 'high', 'close'],
            array_map(
                static fn ($event): string => $event->strategyEvent->current->phase->value,
                $events,
            ),
        );
        $this->assertSame(
            [100.0, 90.0, 95.0, 100.0, 105.0, 110.0, 105.0],
            array_map(
                static fn ($event): float => $event->strategyEvent->current->mid,
                $events,
            ),
        );
        $this->assertEqualsWithDelta(
            [10.0, 20.0, 30.0, 40.0, 50.0, 60.0, 70.0],
            array_map(
                static fn ($event): float => $event->strategyEvent->current->cumulativeVolume,
                $events,
            ),
            0.000001,
        );
    }

    public function test_monte_carlo_kernel_is_repeatable_for_a_fixed_seed(): void
    {
        $trades = Vec::of(
            new MonteCarloTrade(10.0, Option::some(100.0)),
            new MonteCarloTrade(-105.0, Option::some(100.0)),
        );
        $config = new MonteCarloSimulationConfig(
            simulationCount: 100,
            method: MonteCarloSimulationConfig::METHOD_BOOTSTRAP,
            initialCapital: 100.0,
            randomSeed: 43,
        );
        $process = new MonteCarloSimulationProcess(new NativeKernel);

        $first = $process->execute($trades, $config);
        $second = $process->execute($trades, $config);

        $this->assertSame($first->toArray(), $second->toArray());
    }

    public function test_partial_fill_kernel_caps_quantity_by_remaining_amount_or_capacity(): void
    {
        $native = new NativeKernel;

        $this->assertSame(50.0, $native->fillQuantity(100.0, 80.0, 0.0, 0.5, false));
        $this->assertSame(20.0, $native->fillQuantity(100.0, 80.0, 20.0, 0.5, true));
    }

    public function test_native_backtest_calculates_traded_volume_capacity(): void
    {
        $native = new NativeKernel;

        $this->assertSame(25.0, $native->backtestCandleCapacity('100.00000000', 'traded', 0.25));
        $this->assertSame(0.0, $native->backtestCandleCapacity(null, null, 0.25));
        $this->assertSame(0.0, $native->backtestCandleCapacity('100.0', null, 0.25));
    }

    public function test_native_backtest_rejects_non_traded_or_invalid_volume_capacity(): void
    {
        $native = new NativeKernel;

        try {
            $native->backtestCandleCapacity('100.0', 'tick', 0.25);
            $this->fail('Tick volume must not be used as traded liquidity.');
        } catch (\UnexpectedValueException $exception) {
            $this->assertSame(
                'Tick volume is not traded quantity and cannot be used for volume-based partial fills.',
                $exception->getMessage(),
            );
        }

        try {
            $native->backtestCandleCapacity('not-a-number', 'traded', 0.25);
            $this->fail('Invalid volume must be rejected.');
        } catch (\UnexpectedValueException $exception) {
            $this->assertSame(
                'Volume-based partial fills require finite, non-negative candle volume.',
                $exception->getMessage(),
            );
        }
    }

    public function test_native_backtest_calculates_dynamic_slippage_and_maps_invalid_market_data(): void
    {
        $native = new NativeKernel;
        $candle = new MarketPrice([
            'high' => '1.102',
            'low' => '1.1',
            'bid_open' => '1.1',
            'ask_open' => '1.1002',
            'bid_close' => '1.1',
            'ask_close' => '1.1004',
            'volume' => '100',
            'volume_type' => 'traded',
        ]);

        $this->assertSame(12.0, $native->backtestDynamicSlippagePips(
            10.0,
            0.0001,
            1.0,
            0.5,
            2.0,
            0.5,
            12.0,
            true,
            $candle,
        ));

        $candle->setAttribute('volume_type', 'tick');
        try {
            $native->backtestDynamicSlippagePips(
                10.0, 0.0001, 0.0, 0.0, 1.0, 0.0, 10.0, true, $candle,
            );
            $this->fail('Tick volume must not be used for dynamic slippage.');
        } catch (\UnexpectedValueException $exception) {
            $this->assertSame(
                'Dynamic slippage cannot use tick volume as traded liquidity.',
                $exception->getMessage(),
            );
        }

        $candle->setAttribute('volume_type', 'traded');
        $candle->setAttribute('high', '1.0');
        try {
            $native->backtestDynamicSlippagePips(
                10.0, 0.0001, 0.0, 1.0, 0.0, 0.0, 10.0, true, $candle,
            );
            $this->fail('An inverted source candle range must be rejected.');
        } catch (\UnexpectedValueException $exception) {
            $this->assertSame(
                'Dynamic slippage requires valid candle high and low values when the volatility factor is enabled.',
                $exception->getMessage(),
            );
        }
    }

    public function test_native_backtest_applies_signed_slippage_to_execution_prices(): void
    {
        $native = new NativeKernel;

        $this->assertSame(1.1002, $native->backtestApplySlippage(1.1, 2.0, 0.0001, true));
        $this->assertSame(1.0998, $native->backtestApplySlippage(1.1, 2.0, 0.0001, false));
        $this->assertSame(101.5, $native->backtestApplySlippage(100.0, 3.0, 0.5, true));

        $this->expectException(\UnexpectedValueException::class);
        $this->expectExceptionMessage('Calculated slippage produced an invalid execution price.');
        $native->backtestApplySlippage(0.0001, 2.0, 0.0001, false);
    }

    public function test_native_backtest_calculates_gross_realized_profit_and_loss(): void
    {
        $native = new NativeKernel;

        $this->assertSame(30.0, $native->backtestRealizedProfitLoss(100.0, 105.0, 2.0, 3.0, true));
        $this->assertSame(-30.0, $native->backtestRealizedProfitLoss(100.0, 95.0, 2.0, 3.0, true));
        $this->assertSame(30.0, $native->backtestRealizedProfitLoss(100.0, 95.0, 2.0, 3.0, false));
        $this->assertSame(0.3, $native->backtestRealizedProfitLoss(1.1, 1.4, 1.0, 1.0, true));

        $this->expectException(\UnexpectedValueException::class);
        $native->backtestRealizedProfitLoss(100.0, 105.0, -2.0, 3.0, true);
    }

    public function test_native_backtest_resolves_stop_target_and_market_exits(): void
    {
        $native = new NativeKernel;
        $candle = new MarketPrice([
            'open' => '98.0',
            'bid_open' => '97.0',
            'ask_open' => '99.0',
        ]);
        $candle->setAttribute('intrabar_phase', 'open');

        $stop = $native->resolveBacktestExit($candle, StrategySignal::Long, 98.0, 104.0);
        $this->assertSame([
            'reason' => 'stop_loss',
            'price' => 98.0,
            'priceSource' => 'stop_loss',
        ], $stop);

        $candle->setAttribute('bid_open', '104.0');
        $target = $native->resolveBacktestExit($candle, StrategySignal::Long, 98.0, 104.0);
        $this->assertSame([
            'reason' => 'take_profit',
            'price' => 104.0,
            'priceSource' => 'take_profit',
        ], $target);

        $market = $native->resolveBacktestExit(
            $candle,
            StrategySignal::Long,
            98.0,
            104.0,
            'close',
        );
        $this->assertSame([
            'reason' => 'close',
            'price' => 104.0,
            'priceSource' => 'bid_open',
        ], $market);
    }

    public function test_native_backtest_prepares_entry_and_checks_margin(): void
    {
        $native = new NativeKernel;
        $prepared = $native->prepareBacktestEntry(
            strategyQuantity: 1.19,
            quantityStep: 0.25,
            minimumQuantity: 0.5,
            positionMultiplier: 2.0,
            pnlPerPriceUnit: 4.0,
            requestedEntryPrice: 101.0,
            stopLoss: 99.0,
        );

        $this->assertSame([
            'rejectionReason' => null,
            'strategyQuantity' => 1.0,
            'requestedPositionSize' => 2.0,
            'pnlMultiplier' => 2.0,
            'requestedRiskAmount' => 8.0,
        ], $prepared);

        $belowMinimum = $native->prepareBacktestEntry(
            strategyQuantity: 0.4,
            quantityStep: 0.25,
            minimumQuantity: 0.5,
            positionMultiplier: 1.0,
            pnlPerPriceUnit: 1.0,
            requestedEntryPrice: 101.0,
            stopLoss: 99.0,
        );
        $this->assertSame('below_minimum_quantity', $belowMinimum['rejectionReason']);

        $margin = $native->checkBacktestInitialMargin(2.0, 102.0, 10.0, 25.0);
        $this->assertTrue($margin['hasSufficientCapital']);
        $this->assertEqualsWithDelta(20.4, $margin['requiredInitialMargin'], 0.000000001);
        $rejectedMargin = $native->checkBacktestInitialMargin(2.0, 102.0, 10.0, 20.0);
        $this->assertFalse($rejectedMargin['hasSufficientCapital']);
        $this->assertEqualsWithDelta(20.4, $rejectedMargin['requiredInitialMargin'], 0.000000001);
    }

    public function test_trade_cost_kernel_batches_component_formulas(): void
    {
        $costs = (new NativeKernel)->tradeCosts(
            [
                new TradeCostComponentConfig(enabled: true, method: 'per_order', rate: 2.0),
                new TradeCostComponentConfig(enabled: true, method: 'transaction_value_percent', rate: 0.1),
                new TradeCostComponentConfig(enabled: true, method: 'per_quantity', rate: 0.5),
                new TradeCostComponentConfig(enabled: true, method: 'daily_notional_percent', rate: 0.2),
            ],
            [true, true, true, true],
            [true, true, true, true],
            10.0,
            100.0,
        );

        $this->assertEqualsWithDelta([2.0, 0.1, 5.0, 0.2], $costs, 0.000001);
    }

    public function test_trade_cost_kernel_respects_disabled_and_non_applicable_components(): void
    {
        $costs = (new NativeKernel)->tradeCosts(
            [
                new TradeCostComponentConfig(enabled: true, method: 'per_order', rate: 2.0),
                new TradeCostComponentConfig(enabled: true, method: 'transaction_value_percent', rate: 0.1),
                new TradeCostComponentConfig(enabled: false, method: 'per_quantity', rate: 0.5),
            ],
            [true, true, true],
            [true, false, true],
            10.0,
            100.0,
        );

        $this->assertSame([2.0, 0.0, 0.0], $costs);
    }

    public function test_portfolio_event_sort_preserves_the_configured_ordering_rules(): void
    {
        $events = Vec::of(
            new PortfolioCapitalEvent('2026-10-10 10:00:00', false, 0, Option::none(), 'GBP/USD', 1, 0),
            new PortfolioCapitalEvent('2026-10-10 10:00:00', true, 0, Option::none(), 'EUR/USD', 2, 1),
            new PortfolioCapitalEvent('2026-10-10 10:00:00', false, 0, Option::some(0), 'EUR/USD', 1, 2, true),
        );

        $this->assertSame([1, 0, 2], (new NativeKernel)->sortPortfolioEvents($events, true));
        $this->assertSame([2, 1, 0], (new NativeKernel)->sortPortfolioEvents($events, false));
    }
}
