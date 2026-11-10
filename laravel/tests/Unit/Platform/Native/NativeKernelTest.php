<?php

declare(strict_types=1);

namespace Tests\Unit\Platform\Native;

use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\Backtest\Config\TradeCostComponentConfig;
use App\Feature\Backtest\Data\MarketTypeBacktests\PortfolioCapitalEvent;
use App\Feature\Backtest\Process\BuildIntrabarSimulationEventsProcess;
use App\Feature\Backtest\Process\SpecificPairBacktestProcess;
use App\Feature\Backtest\Rules\ActiveTradingSchedule;
use App\Feature\Evaluation\Config\MonteCarloSimulationConfig;
use App\Feature\Evaluation\Data\MonteCarloTrade;
use App\Feature\Evaluation\Process\MonteCarloSimulationProcess;
use App\Feature\MarketPairs\Data\CfdContractSpecification;
use App\Feature\MarketPairs\Data\MarketPairMarketData;
use App\Feature\MarketPairs\Data\MarketPairQuantityUnit;
use App\Feature\MarketPrice\Model\MarketPrice;
use App\Platform\Native\NativeKernel;
use App\Platform\Strategy\Strategy;
use Exact\Collection\Vec;
use Exact\Type\Option\Option;
use Nikaido\Strategy\Enums\StrategySignal;
use Nikaido\Strategy\Models\CashFlowDataCollection;
use Nikaido\Strategy\Models\FundamentalDataCollection;
use Nikaido\Strategy\Models\StrategyExecutionContext;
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

    public function test_backtest_strategy_batch_matches_the_event_strategy(): void
    {
        $candles = Vec::of(
            new MarketPrice([
                'price_date' => '2026-10-10 10:00:00',
                'open' => '100',
                'high' => '102',
                'low' => '98',
                'close' => '101',
                'volume' => '70',
                'volume_type' => 'traded',
            ]),
            new MarketPrice([
                'price_date' => '2026-10-10 11:00:00',
                'open' => '101',
                'high' => '103',
                'low' => '99',
                'close' => '102',
                'volume' => '70',
                'volume_type' => 'traded',
            ]),
        );
        $context = new StrategyExecutionContext(1_000.0, 'units', 1.0);
        $events = (new BuildIntrabarSimulationEventsProcess(new NativeKernel))->execute($candles);
        $marketEvents = static function () use ($events): \Generator {
            foreach ($events as $event) {
                yield $event->strategyEvent;
            }
        };
        $expected = iterator_to_array(
            (new Strategy(new NativeKernel))->execute($marketEvents(), $context),
            false,
        );
        $actual = iterator_to_array(
            (new NativeKernel)->backtestStrategyDecisions($candles, $context->currentCapital, $context->pnlPerPriceUnit),
            false,
        );

        $this->assertEquals($expected, $actual);
    }

    public function test_backtest_strategy_batch_processes_all_candles_across_native_batches(): void
    {
        $start = new \DateTimeImmutable('2026-10-10 10:00:00');
        $candles = [];
        for ($index = 0; $index < 2049; $index++) {
            $candles[] = new MarketPrice([
                'price_date' => $start->modify("+{$index} minutes"),
                'open' => '100',
                'high' => '102',
                'low' => '98',
                'close' => '101',
                'volume' => '70',
                'volume_type' => 'traded',
            ]);
        }

        $candleVector = Vec::fromArray($candles);
        $context = new StrategyExecutionContext(1_000.0, 'units', 1.0);
        $actual = iterator_to_array(
            (new NativeKernel)->backtestStrategyDecisions(
                $candleVector,
                $context->currentCapital,
                $context->pnlPerPriceUnit,
            ),
            false,
        );

        $this->assertCount(2049 * 7, $actual);
    }

    public function test_single_pair_backtest_runs_through_the_one_shot_native_runtime(): void
    {
        $native = new NativeKernel;
        $start = new \DateTimeImmutable('2026-12-01 00:00:00');
        $candleRows = [];
        for ($index = 0; $index < 250; $index++) {
            $close = $index < 205
                ? 100.0 - ($index * 0.05)
                : ($index === 205 ? 110.0 : 110.0 + (($index - 205) * 2.0));
            $candleRows[] = new MarketPrice([
                'price_date' => $start->modify("+{$index} minutes"),
                'open' => (string) ($close - 0.05),
                'high' => (string) ($close + 0.1),
                'low' => (string) ($close - 0.1),
                'close' => (string) $close,
                'volume' => '700',
                'volume_type' => 'traded',
            ]);
        }
        $candles = Vec::fromArray($candleRows);
        $config = new SpecificPairTestConfig(
            base: 'EUR',
            quote: 'USD',
            from: $start,
            to: $start->modify('+249 minutes'),
            activeFrom: ActiveTradingSchedule::fullDay(),
            initialCapital: 10_000,
        );
        $marketData = new MarketPairMarketData(
            candles: $candles,
            quantityUnit: MarketPairQuantityUnit::Units,
            contractSize: '1',
            contractSpecification: new CfdContractSpecification(1, 1, 1, 1, 1, 1),
        );

        $result = (new SpecificPairBacktestProcess(new Strategy($native), native: $native))->execute(
            $config,
            $marketData,
            new FundamentalDataCollection,
            new CashFlowDataCollection,
        );

        $this->assertCount(250 * 7, $result->decisions);
        $this->assertCount(1, $result->orders);
        $order = $result->orders->at(0);
        $this->assertNotEmpty($order->entryFills);
        $this->assertNotEmpty($order->exitFills);
        $this->assertTrue($order->adverseExtreme->isSome());
        $this->assertTrue($order->favorableExtreme->isSome());
        $this->assertGreaterThan(10_000.0, $result->endingCapital);
        $this->assertSame('open', $result->decisions->at(0)->candle->intrabar_phase);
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

    public function test_native_backtest_samples_and_clips_random_slippage_pips(): void
    {
        $native = new NativeKernel;

        $this->assertSame(1.5, $native->backtestSampleRandomSlippagePips(
            1.0, 3.0, 0.0, 1.0, 0, 0.25, 0.0,
        ));
        $this->assertEqualsWithDelta(1.0, $native->backtestSampleRandomSlippagePips(
            0.5, 1.5, 1.0, 10.0, 1, 0.5, 0.25,
        ), 1e-12);
        $this->assertSame(1.5, $native->backtestSampleRandomSlippagePips(
            0.5, 1.5, 1.0, 10.0, 1, 0.5, 0.0,
        ));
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

    public function test_native_backtest_calculates_signed_fixed_point_cash_flow_amounts(): void
    {
        $native = new NativeKernel;

        $this->assertSame(5.0, $native->backtestCashFlowAmount(0.5, 10.0, true));
        $this->assertSame(-5.0, $native->backtestCashFlowAmount(0.5, 10.0, false));
        $this->assertSame(0.3, $native->backtestCashFlowAmount(0.1, 3.0, true));

        $this->expectException(\UnexpectedValueException::class);
        $native->backtestCashFlowAmount(0.5, -1.0, true);
    }

    public function test_native_backtest_evaluates_cash_flow_eligibility_and_amount_together(): void
    {
        $native = new NativeKernel;

        $this->assertSame(
            ['eligible' => true, 'amount' => -5.0],
            $native->backtestEvaluateCashFlow(
                true,
                true,
                2_000_000,
                1_000_000,
                2_000_000,
                2,
                false,
                10.0,
                0.5,
                false,
            ),
        );
        $this->assertSame(
            ['eligible' => true, 'amount' => 0.0],
            $native->backtestEvaluateCashFlow(
                true,
                true,
                2_000_000,
                1_000_000,
                2_000_000,
                1,
                false,
                null,
                0.5,
                true,
            ),
        );
        $this->assertSame(
            ['eligible' => false, 'amount' => 0.0],
            $native->backtestEvaluateCashFlow(
                true,
                true,
                2_000_000,
                3_000_000,
                2_000_000,
                1,
                false,
                10.0,
                0.5,
                true,
            ),
        );
    }

    public function test_native_backtest_consumes_entry_lots_fifo_for_notional_days(): void
    {
        $native = new NativeKernel;

        $result = $native->backtestConsumeEntryNotionalDays([
            ['quantity' => 2.0, 'price' => 100.0, 'timestamp' => 0],
            ['quantity' => 3.0, 'price' => 200.0, 'timestamp' => 86_400],
        ], 3.0, 259_200);
        $this->assertSame(1_000.0, $result['notionalDays']);
        $this->assertSame([2.0, 1.0], $result['consumedQuantities']);
        $this->assertSame([
            ['quantity' => 0.0, 'price' => 100.0, 'timestamp' => 0],
            ['quantity' => 2.0, 'price' => 200.0, 'timestamp' => 86_400],
        ], $result['remainingEntryLots']);

        try {
            $native->backtestConsumeEntryNotionalDays([
                ['quantity' => 2.0, 'price' => 100.0, 'timestamp' => 10],
            ], 1.0, 9);
            $this->fail('Exit fills cannot precede entry fills.');
        } catch (\InvalidArgumentException $exception) {
            $this->assertSame(
                'An exit fill cannot precede its entry fill.',
                $exception->getMessage(),
            );
        }

        try {
            $native->backtestConsumeEntryNotionalDays([
                ['quantity' => 2.0, 'price' => 100.0, 'timestamp' => 0],
            ], 3.0, 86_400);
            $this->fail('Exit quantity cannot exceed entry lots.');
        } catch (\InvalidArgumentException $exception) {
            $this->assertSame(
                'Exit quantity exceeds the remaining entry fill quantities.',
                $exception->getMessage(),
            );
        }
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

        $candle->setAttribute('bid_open', '103.0');
        $strategyClose = $native->resolveBacktestExit(
            $candle,
            StrategySignal::Long,
            98.0,
            104.0,
            hasOpenPosition: true,
            strategyCloseRequested: true,
        );
        $this->assertSame([
            'reason' => 'close',
            'price' => 103.0,
            'priceSource' => 'bid_open',
        ], $strategyClose);

        $noPosition = $native->resolveBacktestExit(
            $candle,
            StrategySignal::Long,
            98.0,
            104.0,
            hasOpenPosition: false,
        );
        $this->assertSame([
            'reason' => null,
            'price' => null,
            'priceSource' => null,
        ], $noPosition);
    }

    public function test_native_backtest_resolves_limit_entry_and_open_price_improvement(): void
    {
        $native = new NativeKernel;

        $this->assertSame(97.0, $native->resolveBacktestLimitEntry(97.0, 99.0, true, true));
        $this->assertSame(99.0, $native->resolveBacktestLimitEntry(98.0, 99.0, true, false));
        $this->assertNull($native->resolveBacktestLimitEntry(101.0, 99.0, true, true));
        $this->assertSame(103.0, $native->resolveBacktestLimitEntry(103.0, 101.0, false, true));
        $this->assertSame(101.0, $native->resolveBacktestLimitEntry(102.0, 101.0, false, false));
        $this->assertNull($native->resolveBacktestLimitEntry(null, 99.0, true, true));
    }

    public function test_native_backtest_caps_slipped_limit_execution_prices_by_side(): void
    {
        $native = new NativeKernel;

        $this->assertSame(99.0, $native->capBacktestLimitExecutionPrice(102.0, 99.0, true));
        $this->assertSame(97.0, $native->capBacktestLimitExecutionPrice(97.0, 99.0, true));
        $this->assertSame(99.0, $native->capBacktestLimitExecutionPrice(98.0, 99.0, false));
        $this->assertSame(102.0, $native->capBacktestLimitExecutionPrice(102.0, 99.0, false));
    }

    public function test_native_backtest_observes_intrabar_quote_and_generic_fallback(): void
    {
        $native = new NativeKernel;
        $candle = new MarketPrice([
            'open' => '100',
            'low' => '97',
            'mid_low' => '98',
            'midpoint' => '100',
            'mid_high' => '102',
            'high' => '103',
            'close' => '101',
        ]);
        $candle->setRawAttributes(array_replace($candle->getAttributes(), [
            'mid_low' => '98',
            'bid_mid_low' => '99.5',
            'ask_mid_low' => '100.5',
        ]), true);
        $candle->setAttribute('intrabar_phase', 'mid_low');

        $this->assertSame(
            ['price' => 99.5, 'source' => 'bid_mid_low'],
            $native->observeBacktestIntrabarPrice($candle, 'bid'),
        );

        $candle->setAttribute('bid_mid_low', null);
        $this->assertSame(
            ['price' => 98.0, 'source' => 'mid_low'],
            $native->observeBacktestIntrabarPrice($candle, 'bid'),
        );

        $candle->setAttribute('mid_low', null);
        $this->assertSame(
            ['price' => null, 'source' => 'mid_low'],
            $native->observeBacktestIntrabarPrice($candle, 'bid'),
        );
    }

    public function test_repeated_limit_entry_ffi_calls_do_not_corrupt_intrabar_output(): void
    {
        $intrabarNative = new NativeKernel;
        $backtestNative = new NativeKernel;
        $makeCandle = static fn (float $askLow): MarketPrice => new MarketPrice([
            'open' => 100.0,
            'high' => 100.0,
            'low' => 100.0,
            'close' => 100.0,
            'bid_open' => 100.0,
            'bid_high' => 100.0,
            'bid_low' => 100.0,
            'bid_close' => 100.0,
            'ask_open' => 100.0,
            'ask_high' => 100.0,
            'ask_low' => $askLow,
            'ask_close' => 100.0,
        ]);
        $points = $intrabarNative->buildIntrabar(Vec::of(
            $makeCandle(100.0),
            $makeCandle(98.0),
            $makeCandle(99.5),
        ));
        for ($index = 0; $index < 1_000; $index++) {
            $askLow = [100.0, 98.0, 99.5][$index % 3];
            $backtestNative->resolveBacktestLimitEntry($askLow, 99.0, true, $index % 7 === 0);
        }
        for ($index = 0; $index < 21; $index++) {
            $this->assertSame($index % 7, $points[$index]->phase);
        }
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

    public function test_native_backtest_accounts_for_entry_fill_average_price_and_risk(): void
    {
        $native = new NativeKernel;

        $firstFill = $native->backtestRecordEntryFill(
            previousEntryPrice: 100.0,
            previousPositionSize: 0.0,
            previousRemainingPositionSize: 0.0,
            remainingEntryQuantity: 2.0,
            fillQuantity: 1.0,
            fillPrice: 101.0,
            stopLoss: 90.0,
            pnlMultiplier: 2.0,
        );
        $this->assertSame([
            'entryPrice' => 101.0,
            'positionSize' => 1.0,
            'riskAmount' => 22.0,
            'remainingEntryQuantity' => 1.0,
            'remainingPositionSize' => 1.0,
            'fillRatio' => 0.5,
            'status' => 'partially_filled',
        ], $firstFill);

        $secondFill = $native->backtestRecordEntryFill(
            previousEntryPrice: $firstFill['entryPrice'],
            previousPositionSize: $firstFill['positionSize'],
            previousRemainingPositionSize: $firstFill['remainingPositionSize'],
            remainingEntryQuantity: $firstFill['remainingEntryQuantity'],
            fillQuantity: 1.0,
            fillPrice: 103.0,
            stopLoss: 90.0,
            pnlMultiplier: 2.0,
        );
        $this->assertSame([
            'entryPrice' => 102.0,
            'positionSize' => 2.0,
            'riskAmount' => 48.0,
            'remainingEntryQuantity' => 0.0,
            'remainingPositionSize' => 2.0,
            'fillRatio' => 1.0,
            'status' => 'filled',
        ], $secondFill);

        $this->expectException(\UnexpectedValueException::class);
        $native->backtestRecordEntryFill(100.0, 0.0, 0.0, 2.0, -1.0, 101.0, 90.0, 2.0);
    }

    public function test_native_backtest_accounts_for_exit_fill_pnl_costs_and_close_price(): void
    {
        $native = new NativeKernel;

        $firstFill = $native->backtestRecordExitFill(
            entryPrice: 100.0,
            exitPrice: 105.0,
            quantity: 2.0,
            pnlMultiplier: 3.0,
            isLong: true,
            remainingPositionSize: 5.0,
            closedPositionSize: 0.0,
            closePrice: null,
            realizedProfitLoss: 10.0,
            grossRealizedProfitLoss: 20.0,
            tradeCosts: [1.25, 0.75],
        );
        $this->assertSame(30.0, $firstFill['grossProfitLoss']);
        $this->assertSame(28.0, $firstFill['netProfitLoss']);
        $this->assertSame(38.0, $firstFill['realizedProfitLoss']);
        $this->assertSame(50.0, $firstFill['grossRealizedProfitLoss']);
        $this->assertSame(2.0, $firstFill['totalCosts']);
        $this->assertSame(3.0, $firstFill['remainingPositionSize']);
        $this->assertSame(2.0, $firstFill['closedPositionSize']);
        $this->assertSame(105.0, $firstFill['closePrice']);

        $nextFill = $native->backtestRecordExitFill(
            entryPrice: 100.0,
            exitPrice: 110.0,
            quantity: 1.0,
            pnlMultiplier: 3.0,
            isLong: true,
            remainingPositionSize: $firstFill['remainingPositionSize'],
            closedPositionSize: $firstFill['closedPositionSize'],
            closePrice: $firstFill['closePrice'],
            realizedProfitLoss: $firstFill['realizedProfitLoss'],
            grossRealizedProfitLoss: $firstFill['grossRealizedProfitLoss'],
            tradeCosts: [2.0],
        );
        $this->assertSame(28.0, $nextFill['netProfitLoss']);
        $this->assertSame(2.0, $nextFill['remainingPositionSize']);
        $this->assertSame(3.0, $nextFill['closedPositionSize']);
        $this->assertEqualsWithDelta(106.66666666666667, $nextFill['closePrice'], 1e-12);

        $this->expectException(\UnexpectedValueException::class);
        $native->backtestRecordExitFill(100.0, 105.0, 1.0, 1.0, true, 1.0, 0.0, null, 0.0, 0.0, [-1.0]);
    }

    public function test_native_backtest_applies_capital_adjustments_at_fixed_point_precision(): void
    {
        $native = new NativeKernel;

        $this->assertSame(
            10_000.0,
            $native->backtestApplyCapitalAdjustments(10_000.0, [0.3, -0.1, -0.2]),
        );
        $this->assertSame(
            9_999.0,
            $native->backtestApplyCapitalAdjustments(10_000.0, [-1.25, -0.75, 1.0]),
        );
        $this->assertSame(10_000.0, $native->backtestApplyCapitalAdjustments(10_000.0, []));

        $this->expectException(\UnexpectedValueException::class);
        $native->backtestApplyCapitalAdjustments(10_000.0, [1.0e20]);
    }

    public function test_native_backtest_accumulates_component_cost_totals_at_fixed_point_precision(): void
    {
        $native = new NativeKernel;

        $this->assertSame(
            [12.5, 0.3, 0.0],
            $native->backtestAccumulateTradeCostTotals(
                [10.0, 0.1, 0.0],
                [2.5, 0.2, 0.0],
            ),
        );
        $this->assertSame(
            [10.0, 10.0],
            $native->backtestAccumulateTradeCostTotals([10.0, 10.0], [0.0, 0.0]),
        );

        $this->expectException(\UnexpectedValueException::class);
        $native->backtestAccumulateTradeCostTotals([10.0], [-1.0]);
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

    public function test_native_transaction_costs_resolve_side_and_per_order_charges(): void
    {
        $native = new NativeKernel;
        $components = [
            new TradeCostComponentConfig(true, 'per_order', 2.0),
            new TradeCostComponentConfig(true, 'per_order', 3.0, 'entry'),
            new TradeCostComponentConfig(true, 'transaction_value_percent', 0.1, 'exit'),
        ];

        $entry = $native->backtestTransactionCosts($components, [false, false, false], 'entry', 5.0, 1.0, 20.0);
        $this->assertSame([2.0, 3.0, 0.0], $entry['costs']);
        $this->assertSame([true, true, false], $entry['applies']);
        $this->assertSame([true, true, false], $entry['newlyCharged']);

        $repeatedEntry = $native->backtestTransactionCosts($components, [true, true, false], 'entry', 5.0, 1.0, 20.0);
        $this->assertSame([0.0, 0.0, 0.0], $repeatedEntry['costs']);
        $this->assertSame([false, false, false], $repeatedEntry['newlyCharged']);

        $exit = $native->backtestTransactionCosts($components, [false, false, false], 'exit', 5.0, 1.0, 20.0);
        $this->assertSame([2.0, 0.0, 0.1], $exit['costs']);
        $this->assertSame([true, false, true], $exit['applies']);
        $this->assertSame([true, false, false], $exit['newlyCharged']);

        $perQuantity = $native->backtestTransactionCosts(
            [new TradeCostComponentConfig(true, 'per_quantity', 0.5)],
            [false],
            'entry',
            10.0,
            2.0,
            10.0,
        );
        $this->assertSame([2.5], $perQuantity['costs']);

        $this->expectException(\InvalidArgumentException::class);
        $native->backtestTransactionCosts(
            [new TradeCostComponentConfig(true, 'daily_notional_percent', 0.2)],
            [false],
            'exit',
            5.0,
            1.0,
            100.0,
        );
    }

    public function test_native_backtest_tracks_long_and_short_excursion_extremes_with_quote_fallbacks(): void
    {
        $native = new NativeKernel;

        $long = $native->backtestUpdateExcursionExtremes(
            true,
            98.0,
            112.0,
            NAN,
            NAN,
            97.0,
            113.0,
            99.0,
            111.0,
        );
        $this->assertSame(['price' => 98.0, 'source' => 'bid_low'], $long['adverse']);
        $this->assertSame(['price' => 112.0, 'source' => 'bid_high'], $long['favorable']);

        $short = $native->backtestUpdateExcursionExtremes(
            false,
            NAN,
            NAN,
            NAN,
            NAN,
            97.0,
            113.0,
            112.0,
            98.0,
        );
        $this->assertSame(['price' => 113.0, 'source' => 'high'], $short['adverse']);
        $this->assertSame(['price' => 97.0, 'source' => 'low'], $short['favorable']);

        $unchanged = $native->backtestUpdateExcursionExtremes(
            true,
            98.0,
            112.0,
            NAN,
            NAN,
            97.0,
            113.0,
            98.0,
            112.0,
        );
        $this->assertSame([
            'adverse' => null,
            'favorable' => null,
            'stopLoss' => null,
            'takeProfit' => null,
        ], $unchanged);
    }

    public function test_native_backtest_updates_closest_stop_and_take_observations_only_when_distance_improves(): void
    {
        $native = new NativeKernel;

        $initial = $native->backtestUpdateExcursionExtremes(
            true, NAN, NAN, NAN, NAN, NAN, NAN, null, null,
            1.096751, 1.09, 1.12,
        );
        $this->assertSame(0.006751, $initial['stopLoss']);
        $this->assertSame(0.023249, $initial['takeProfit']);

        $updates = $native->backtestUpdateExcursionExtremes(
            true, NAN, NAN, NAN, NAN, NAN, NAN, null, null,
            1.096751, 1.09, 1.12, 0.0067, 0.03,
        );
        $this->assertNull($updates['stopLoss']);
        $this->assertSame(0.023249, $updates['takeProfit']);

        $unchanged = $native->backtestUpdateExcursionExtremes(
            true, NAN, NAN, NAN, NAN, NAN, NAN, null, null,
            1.096751, 1.09, 1.12, 0.006751, 0.023249,
        );
        $this->assertSame(['stopLoss' => null, 'takeProfit' => null], [
            'stopLoss' => $unchanged['stopLoss'],
            'takeProfit' => $unchanged['takeProfit'],
        ]);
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
