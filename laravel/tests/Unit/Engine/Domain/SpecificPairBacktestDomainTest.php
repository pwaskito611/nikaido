<?php

declare(strict_types=1);

namespace Tests\Unit\Engine\Domain;

use App\Feature\Backtest\Action\RunSpecificPairBacktestAction;
use App\Feature\Backtest\Config\FixedSlippageConfig;
use App\Feature\Backtest\Config\PartialFillConfig;
use App\Feature\Backtest\Config\PartialFillMode;
use App\Feature\Backtest\Config\SlippageMode;
use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\Backtest\Config\TradeCostComponentConfig;
use App\Feature\Backtest\Config\TradeCostConfig;
use App\Feature\Backtest\Config\UnfilledOrderPolicy;
use App\Feature\Backtest\Data\BacktestOrderHistoryEntry;
use App\Feature\Backtest\Data\SpecificPairBacktestResult;
use App\Feature\Backtest\Process\BuildIntrabarSimulationEventsProcess;
use App\Feature\Backtest\Process\SpecificPairBacktestProcess;
use App\Feature\Backtest\Process\TradeCostCalculator;
use App\Feature\CashFlows\Action\LoadMarketPairCashFlowsForBacktestAction;
use App\Feature\Fundamentals\Action\LoadFundamentalDataForBacktestAction;
use App\Feature\MarketPairs\Data\CfdContractSpecification;
use App\Feature\MarketPairs\Data\MarketPairMarketData;
use App\Feature\MarketPairs\Data\MarketPairQuantityUnit;
use App\Feature\MarketPairs\Model\MarketPair;
use App\Feature\MarketPairs\Repository\MarketPairRepository;
use App\Feature\MarketPrice\Model\MarketPrice;
use App\Platform\Native\NativeKernel;
use App\Platform\Strategy\Strategy;
use DateTimeImmutable;
use DateTimeInterface;
use Exact\Collection\Vec;
use Illuminate\Database\Eloquent\Collection as EloquentCollection;
use Illuminate\Foundation\Testing\RefreshDatabase;
use Mockery;
use Nikaido\Strategy\Enums\IntrabarPhase;
use Nikaido\Strategy\Enums\StrategySignal;
use Nikaido\Strategy\Models\CashFlowDataCollection;
use Nikaido\Strategy\Models\CashFlowEventData;
use Nikaido\Strategy\Models\FundamentalDataCollection;
use Nikaido\Strategy\Models\StrategyDecision;
use Nikaido\Strategy\Models\StrategyExecutionContext;
use Tests\TestCase;

class SpecificPairBacktestDomainTest extends TestCase
{
    use RefreshDatabase;

    protected function tearDown(): void
    {
        Mockery::close();

        parent::tearDown();
    }

    public function test_intrabar_events_follow_bullish_path_and_split_volume_without_leaking_current_candle(): void
    {
        $candle = $this->candle('2026-10-10 10:00:00', [
            'open' => 100,
            'low' => 90,
            'high' => 110,
            'close' => 105,
            'volume' => 100,
            'volume_type' => 'traded',
            'bid_open' => 99.5,
            'bid_low' => 89.5,
            'bid_high' => 109.5,
            'bid_close' => 104.5,
            'ask_open' => 100.5,
            'ask_low' => 90.5,
            'ask_high' => 110.5,
            'ask_close' => 105.5,
        ]);

        $events = iterator_to_array(
            (new BuildIntrabarSimulationEventsProcess)->execute(Vec::fromArray([$candle])),
            false,
        );

        $this->assertSame(
            [IntrabarPhase::Open, IntrabarPhase::Low, IntrabarPhase::MidLow, IntrabarPhase::Midpoint, IntrabarPhase::MidHigh, IntrabarPhase::High, IntrabarPhase::Close],
            array_map(static fn ($event): IntrabarPhase => $event->strategyEvent->current->phase, $events),
        );
        $this->assertSame([100.0, 90.0, 95.0, 100.0, 105.0, 110.0, 105.0], array_map(
            static fn ($event): float => $event->strategyEvent->current->mid,
            $events,
        ));
        $this->assertEqualsWithDelta(1.0, $events[3]->strategyEvent->current->ask - $events[3]->strategyEvent->current->bid, 0.000001);
        $this->assertEqualsWithDelta(100.0, array_sum(array_map(
            static fn ($event): float => $event->strategyEvent->current->volume ?? 0.0,
            $events,
        )), 0.000001);
        $this->assertTrue($events[0]->strategyEvent->previousCandles->isEmpty());
        $this->assertTrue($events[6]->strategyEvent->previousCandles->isEmpty());
    }

    public function test_intrabar_bearish_path_reverses_extremes_and_exposes_only_completed_history(): void
    {
        $previousCandle = $this->candle('2026-10-10 09:00:00', ['close' => 100]);
        $bearishCandle = $this->candle('2026-10-10 10:00:00', [
            'open' => 105,
            'high' => 110,
            'low' => 90,
            'close' => 95,
        ]);

        $events = iterator_to_array(
            (new BuildIntrabarSimulationEventsProcess)->execute(Vec::fromArray([$previousCandle, $bearishCandle])),
            false,
        );

        $this->assertSame(
            [IntrabarPhase::Open, IntrabarPhase::High, IntrabarPhase::MidHigh, IntrabarPhase::Midpoint, IntrabarPhase::MidLow, IntrabarPhase::Low, IntrabarPhase::Close],
            array_map(static fn ($event): IntrabarPhase => $event->strategyEvent->current->phase, array_slice($events, 7)),
        );
        $this->assertSame(1, $events[7]->strategyEvent->previousCandles->count());
        $this->assertSame('100.000000', $events[7]->strategyEvent->previousCandles->first()->close);
        $this->assertSame(1, $events[13]->strategyEvent->previousCandles->count());
    }

    public function test_intrabar_strategy_generator_stays_in_lockstep_with_simulation_events(): void
    {
        $pair = new MarketPair(['quantity_unit' => 'units']);
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', [
                'open' => 100,
                'low' => 99.5,
                'high' => 101,
                'close' => 100.5,
                'bid_open' => 99.9,
                'bid_low' => 99.4,
                'bid_high' => 100.9,
                'bid_close' => 100.4,
                'ask_open' => 100.1,
                'ask_low' => 99.6,
                'ask_high' => 101.1,
                'ask_close' => 100.6,
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturnUsing(
            static function (iterable $events, StrategyExecutionContext $context): \Generator {
                foreach ($events as $event) {
                    yield $event->current->phase === IntrabarPhase::Open
                        ? new StrategyDecision(StrategySignal::Long, 98, 103, 1)
                        : new StrategyDecision(StrategySignal::None, null, null);
                }
            },
        );

        $result = (new RunSpecificPairBacktestAction(
            $repository,
            new SpecificPairBacktestProcess($strategy),
            app(LoadFundamentalDataForBacktestAction::class),
            app(LoadMarketPairCashFlowsForBacktestAction::class),
        ))->execute(new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
        ));

        $this->assertSame(7, $result->decisions->count());
        $this->assertSame(1, $result->orders->count());
        $this->assertSame(StrategySignal::Long, $result->decisions->at(0)->signal);
        $this->assertSame('open', $result->decisions->at(0)->candle->intrabar_phase);
        $this->assertSame('close', $result->decisions->at(6)->candle->intrabar_phase);
        $this->assertSame(1.0, $result->orders->first()->remainingPositionSize);
    }

    public function test_unbounded_strategy_decision_generator_is_stopped_at_finite_event_count(): void
    {
        $pair = new MarketPair(['quantity_unit' => 'units']);
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', [
                'open' => 100,
                'low' => 99,
                'high' => 101,
                'close' => 100,
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturnUsing(
            static function (iterable $events, StrategyExecutionContext $context): \Generator {
                return (static function (): \Generator {
                    while (true) {
                        yield new StrategyDecision(StrategySignal::None, null, null);
                    }
                })();
            },
        );

        $this->expectException(\UnexpectedValueException::class);
        (new RunSpecificPairBacktestAction(
            $repository,
            new SpecificPairBacktestProcess($strategy),
            app(LoadFundamentalDataForBacktestAction::class),
            app(LoadMarketPairCashFlowsForBacktestAction::class),
        ))->execute(new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
        ));
    }

    public function test_confirmed_cash_flows_are_point_in_time_available_and_credit_an_open_long_position(): void
    {
        $pair = new MarketPair(['quantity_unit' => 'units']);
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-03-01 00:00:00', ['open' => 100]),
            $this->candle('2026-03-02 00:00:00', ['open' => 100]),
            $this->candle('2026-03-03 00:00:00', ['open' => 100]),
        ]));
        $cashFlows = new CashFlowDataCollection([
            new CashFlowEventData(
                1,
                'dividend_adjustment',
                0.5,
                new DateTimeImmutable('2026-03-02 00:00:00'),
                new DateTimeImmutable('2026-03-01 00:00:00'),
                new DateTimeImmutable('2026-03-02 00:00:00'),
                null,
                null,
                'confirmed',
                'test',
            ),
        ]);
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')
            ->once()
            ->withArgs(function (iterable $candles, StrategyExecutionContext $context): bool {
                $this->assertSame([], $context->cashFlows()->availableAt(new DateTimeImmutable('2026-03-01 00:00:00')));
                $this->assertCount(1, $context->cashFlows()->availableAt(new DateTimeImmutable('2026-03-02 00:00:00')));

                return true;
            })
            ->andReturn(Vec::fromArray([
                new StrategyDecision(StrategySignal::Long, 90, 120, 10),
                new StrategyDecision(StrategySignal::None, null, null),
                new StrategyDecision(StrategySignal::Close, null, null),
            ]));

        $result = (new SpecificPairBacktestProcess($strategy))->execute(
            new SpecificPairTestConfig(
                'AAPL',
                'USD',
                new DateTimeImmutable('2026-03-01 00:00:00'),
                new DateTimeImmutable('2026-03-03 23:59:59'),
                false,
                false,
                initialCapital: 10000,
                includeCashFlows: true,
            ),
            $this->marketData($pair),
            new FundamentalDataCollection,
            $cashFlows,
        );

        $this->assertSame(10005.0, $result->endingCapital);
        $this->assertSame(5.0, $result->cashFlows->at(0)['amount']);
    }

    public function test_a_short_position_pays_cash_flow_and_an_entry_on_ex_date_is_not_entitled(): void
    {
        $pair = new MarketPair(['quantity_unit' => 'units']);
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-03-01 00:00:00', ['open' => 100]),
            $this->candle('2026-03-02 00:00:00', ['open' => 100]),
            $this->candle('2026-03-03 00:00:00', ['open' => 100]),
        ]));
        $cashFlows = new CashFlowDataCollection([
            new CashFlowEventData(
                1,
                'dividend_adjustment',
                0.5,
                new DateTimeImmutable('2026-03-02 00:00:00'),
                null,
                new DateTimeImmutable('2026-03-02 00:00:00'),
                null,
                null,
                'confirmed',
                null,
            ),
        ]);
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Short, 110, 80, 10),
            new StrategyDecision(StrategySignal::None, null, null),
            new StrategyDecision(StrategySignal::Close, null, null),
        ]));

        $shortResult = (new SpecificPairBacktestProcess($strategy))->execute(
            new SpecificPairTestConfig(
                'AAPL',
                'USD',
                new DateTimeImmutable('2026-03-01 00:00:00'),
                new DateTimeImmutable('2026-03-03 23:59:59'),
                false,
                false,
                initialCapital: 10000,
                includeCashFlows: true,
            ),
            $this->marketData($pair),
            new FundamentalDataCollection,
            $cashFlows,
        );
        $this->assertSame(9995.0, $shortResult->endingCapital);
        $this->assertSame(-5.0, $shortResult->cashFlows->at(0)['amount']);

        $entryOnExDateStrategy = Mockery::mock(Strategy::class);
        $entryOnExDateStrategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::None, null, null),
            new StrategyDecision(StrategySignal::Long, 90, 120, 10),
            new StrategyDecision(StrategySignal::Close, null, null),
        ]));
        $entryOnExDateResult = (new SpecificPairBacktestProcess($entryOnExDateStrategy))->execute(
            new SpecificPairTestConfig(
                'AAPL',
                'USD',
                new DateTimeImmutable('2026-03-01 00:00:00'),
                new DateTimeImmutable('2026-03-03 23:59:59'),
                false,
                false,
                initialCapital: 10000,
                includeCashFlows: true,
            ),
            $this->marketData($pair),
            new FundamentalDataCollection,
            $cashFlows,
        );
        $this->assertSame(10000.0, $entryOnExDateResult->endingCapital);
        $this->assertTrue($entryOnExDateResult->cashFlows->isEmpty());
    }

    public function test_trade_costs_are_applied_to_entry_exit_and_holding_events(): void
    {
        $pair = new MarketPair(['quantity_unit' => 'units']);
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', ['open' => 100, 'ask_open' => 100]),
            $this->candle('2026-10-10 09:00:00', [
                'open' => 110,
                'high' => 115,
                'low' => 105,
                'close' => 110,
                'bid_close' => 110,
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->twice()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->twice()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 90, 120, 10),
            new StrategyDecision(StrategySignal::Close, null, null),
        ]));

        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-10 23:59:59'),
            false,
            false,
            tradeCosts: new TradeCostConfig(
                enabled: true,
                components: [
                    'commission' => new TradeCostComponentConfig(true, 'transaction_value_percent', 1),
                    'exchange_fee' => new TradeCostComponentConfig(true, 'per_order', 2),
                    'financing_fee' => new TradeCostComponentConfig(true, 'daily_notional_percent', 1),
                ],
            ),
        );

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute($config);
        $order = $results->orders->at(0);

        $this->assertEqualsWithDelta(100.0, $order->grossRealizedProfitLoss, 0.000001);
        $this->assertEqualsWithDelta(65.0, $order->realizedProfitLoss, 0.000001);
        $this->assertEqualsWithDelta(10065.0, $results->endingCapital, 0.000001);
        $this->assertEqualsWithDelta(21.0, $order->tradeCostTotals['commission'], 0.000001);
        $this->assertEqualsWithDelta(4.0, $order->tradeCostTotals['exchange_fee'], 0.000001);
        $this->assertEqualsWithDelta(10.0, $order->tradeCostTotals['financing_fee'], 0.000001);
        $this->assertEqualsWithDelta(77.0, $order->exitFills->at(0)->profitLoss, 0.000001);
        $this->assertEqualsWithDelta(12.0, array_sum($order->entryFills->at(0)->tradeCosts), 0.000001);

        $disabledConfig = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-10 23:59:59'),
            false,
            false,
            tradeCosts: new TradeCostConfig(enabled: false, components: $config->tradeCosts->components()),
        );
        $disabledOrder = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))
            ->execute($disabledConfig)->orders->at(0);
        $this->assertEqualsWithDelta(100.0, $disabledOrder->realizedProfitLoss, 0.000001);
        $this->assertSame(0.0, array_sum($disabledOrder->tradeCostTotals));
    }

    public function test_small_percent_fees_scale_to_large_transaction_values(): void
    {
        $cost = (new TradeCostCalculator)->transaction(
            new TradeCostComponentConfig(true, 'transaction_value_percent', 0.001),
            quantity: 1.0,
            transactionValue: 1_234_567_890_123.45,
            chargePerOrder: true,
        );

        $this->assertSame(12_345_678.9012345, $cost);
    }

    public function test_repeated_fractional_costs_accumulate_without_binary_drift(): void
    {
        $order = new BacktestOrderHistoryEntry(
            id: 1,
            signal: 'long',
            openDate: '2026-10-09 09:00:00',
            entryPrice: 10.0,
            entryPriceSource: 'ask_open',
            stopLoss: 9.0,
            takeProfit: 12.0,
            strategyQuantity: 100,
            quantityUnit: 'units',
            quantityMultiplier: 1.0,
            pnlMultiplier: 1.0,
            requestedRiskAmount: 100.0,
            positionSize: 0.0,
            requestedPositionSize: 100.0,
            capitalAtOpen: 10_000.0,
        );
        $native = new NativeKernel;

        for ($fill = 0; $fill < 100; $fill++) {
            $entryAccounting = $native->backtestRecordEntryFill(
                $order->entryPrice,
                $order->positionSize,
                $order->remainingPositionSize,
                $order->remainingEntryQuantity,
                1.0,
                10.0,
                $order->stopLoss,
                $order->pnlMultiplier,
            );
            $order->recordEntryFill(1.0, 10.0, '2026-10-09 09:00:00', 'ask_open', $entryAccounting);

            $tradeCosts = ['commission' => 0.1];
            $components = array_keys($order->tradeCostTotals);
            $updatedTotals = array_combine($components, $native->backtestAccumulateTradeCostTotals(
                array_values($order->tradeCostTotals),
                array_map(static fn (string $component): float => $tradeCosts[$component] ?? 0.0, $components),
            ));
            $realizedProfitLoss = $native->backtestApplyCapitalAdjustments(
                $order->realizedProfitLoss,
                [-0.1],
            );
            $order->recordEntryTradeCosts($tradeCosts, $realizedProfitLoss, $updatedTotals);
        }

        $this->assertSame(10.0, $order->tradeCostTotals['commission']);
        $this->assertSame(-10.0, $order->realizedProfitLoss);
    }

    public function test_fractional_exit_fees_do_not_turn_a_break_even_trade_into_a_loss(): void
    {
        $pair = new MarketPair(['quantity_unit' => 'units']);
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', ['open' => 10.0, 'ask_open' => 10.0]),
            $this->candle('2026-10-09 10:00:00', [
                'open' => 10.3,
                'high' => 10.3,
                'low' => 10.3,
                'close' => 10.3,
                'bid_close' => 10.3,
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 9.0, 12.0, 1),
            new StrategyDecision(StrategySignal::Close, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'ABC',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
            tradeCosts: new TradeCostConfig(
                enabled: true,
                components: [
                    'commission' => new TradeCostComponentConfig(true, 'per_order', 0.1, 'exit'),
                    'exchange_fee' => new TradeCostComponentConfig(true, 'per_order', 0.2, 'exit'),
                ],
            ),
        );

        $result = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))
            ->execute($config);

        $this->assertSame(0.3, $result->orders->at(0)->grossRealizedProfitLoss);
        $this->assertSame(0.1, $result->orders->at(0)->tradeCostTotals['commission']);
        $this->assertSame(0.2, $result->orders->at(0)->tradeCostTotals['exchange_fee']);
        $this->assertSame(0.0, $result->orders->at(0)->profitLoss);
        $this->assertSame(10_000.0, $result->endingCapital);
    }

    public function test_borrow_fees_are_charged_for_short_positions_only(): void
    {
        $pair = new MarketPair(['quantity_unit' => 'units']);
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', ['open' => 100, 'bid_open' => 100]),
            $this->candle('2026-10-10 09:00:00', [
                'open' => 90,
                'high' => 95,
                'low' => 85,
                'close' => 90,
                'ask_close' => 90,
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Short, 110, 80, 10),
            new StrategyDecision(StrategySignal::Close, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'ABC',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-10 23:59:59'),
            false,
            false,
            tradeCosts: new TradeCostConfig(
                enabled: true,
                components: [
                    'borrow_fee' => new TradeCostComponentConfig(true, 'daily_notional_percent', 1),
                ],
            ),
        );

        $order = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))
            ->execute($config)->orders->at(0);

        $this->assertEqualsWithDelta(100.0, $order->grossRealizedProfitLoss, 0.000001);
        $this->assertEqualsWithDelta(10.0, $order->tradeCostTotals['borrow_fee'], 0.000001);
        $this->assertEqualsWithDelta(90.0, $order->realizedProfitLoss, 0.000001);
    }

    public function test_per_quantity_and_transaction_value_fees_use_contract_size_without_currency_conversion(): void
    {
        $pair = new MarketPair(['quantity_unit' => 'contract', 'contract_size' => '10.00000000']);
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', ['open' => 100, 'ask_open' => 100]),
            $this->candle('2026-10-09 10:00:00', [
                'open' => 110,
                'high' => 115,
                'low' => 105,
                'close' => 110,
                'bid_close' => 110,
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 90, 120, 2),
            new StrategyDecision(StrategySignal::Close, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'ABC',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
            tradeCosts: new TradeCostConfig(
                enabled: true,
                components: [
                    'commission' => new TradeCostComponentConfig(true, 'per_quantity', 0.5),
                    'exchange_fee' => new TradeCostComponentConfig(true, 'transaction_value_percent', 0.1),
                    'transaction_tax' => new TradeCostComponentConfig(true, 'transaction_value_percent', 1, 'exit'),
                ],
            ),
        );

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute($config);
        $order = $results->orders->at(0);

        $this->assertEqualsWithDelta(200.0, $order->grossRealizedProfitLoss, 0.000001);
        $this->assertEqualsWithDelta(2.0, $order->tradeCostTotals['commission'], 0.000001);
        $this->assertEqualsWithDelta(4.2, $order->tradeCostTotals['exchange_fee'], 0.000001);
        $this->assertEqualsWithDelta(22.0, $order->tradeCostTotals['transaction_tax'], 0.000001);
        $this->assertEqualsWithDelta(171.8, $order->realizedProfitLoss, 0.000001);
    }

    public function test_manual_contract_size_calculates_position_risk_and_pnl_from_filled_quantity(): void
    {
        $pair = new MarketPair(['quantity_unit' => 'lot', 'contract_size' => '100000.00000000']);
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', ['ask_open' => '1.1000']),
            $this->candle('2026-10-09 10:00:00', [
                'bid_open' => '1.1020',
                'bid_close' => '1.1020',
                'bid_low' => '1.1010',
                'bid_high' => '1.1030',
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 1.09, 1.2, '2.5'),
            new StrategyDecision(StrategySignal::Close, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
        );

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute($config);
        $order = $results->orders->at(0);

        $this->assertSame(250000.0, $order->requestedPositionSize);
        $this->assertSame(250000.0, $order->positionSize);
        $this->assertSame(2.5, $order->strategyQuantity);
        $this->assertSame('lot', $order->quantityUnit);
        $this->assertSame(2500.0, $order->riskAmount);
        $this->assertSame(500.0, $order->profitLoss);
        $this->assertSame(10500.0, $results->endingCapital);
    }

    public function test_strategy_receives_updated_capital_before_sizing_the_next_entry(): void
    {
        $pair = new MarketPair(['quantity_unit' => 'units']);
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', [
                'open' => 1.0,
                'high' => 1.05,
                'low' => 0.95,
                'close' => 1.0,
            ]),
            $this->candle('2026-10-09 10:00:00', [
                'open' => 1.1,
                'high' => 1.2,
                'low' => 1.05,
                'close' => 1.15,
            ]),
            $this->candle('2026-10-09 11:00:00', [
                'open' => 1.15,
                'high' => 1.16,
                'low' => 1.14,
                'close' => 1.15,
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturnUsing(
            function (iterable $marketEvents, StrategyExecutionContext $context): \Generator {
                foreach ($marketEvents as $event) {
                    if ($event->current->phase === IntrabarPhase::Open && $event->previousCandles->isEmpty()) {
                        yield new StrategyDecision(StrategySignal::Long, 0.9, 1.2, 1000.0);

                        continue;
                    }
                    if ($event->current->phase === IntrabarPhase::Open && $event->previousCandles->count() === 2) {
                        yield new StrategyDecision(
                            StrategySignal::Long,
                            1.05,
                            1.4,
                            $context->currentCapital * 0.01 / 0.1,
                        );

                        continue;
                    }

                    yield new StrategyDecision(StrategySignal::None, null, null);
                }
            },
        );

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute(new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
        ));

        $firstOrder = $results->orders->at(0);
        $secondOrder = $results->orders->at(1);
        $this->assertSame(10200.0, $firstOrder->capitalAfterClose);
        $this->assertSame(1020.0, $secondOrder->strategyQuantity);
        $this->assertSame(102.0, $secondOrder->requestedRiskAmount);
    }

    public function test_entry_signal_without_positive_quantity_is_rejected(): void
    {
        $pair = new MarketPair;
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00'),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 1.0, 1.2),
        ]));

        $this->expectException(\UnexpectedValueException::class);
        $this->expectExceptionMessage('An entry signal must include a positive quantity.');

        (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute(new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
        ));
    }

    public function test_unit_quantity_is_used_directly_without_lot_multiplier(): void
    {
        $pair = new MarketPair(['quantity_unit' => 'units', 'contract_size' => '100000.00000000']);
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00'),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 1.0, 1.2, '2.5'),
        ]));

        $order = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))
            ->execute(new SpecificPairTestConfig(
                'EUR',
                'USD',
                new DateTimeImmutable('2026-10-09 00:00:00'),
                new DateTimeImmutable('2026-10-09 23:59:59'),
                false,
                false,
            ))->orders->at(0);

        $this->assertSame(2.5, $order->requestedPositionSize);
        $this->assertSame('units', $order->quantityUnit);
        $this->assertSame(1.0, $order->quantityMultiplier);
    }

    public function test_futures_contract_size_and_tick_value_scale_risk_and_profit(): void
    {
        $pair = new MarketPair(['quantity_unit' => 'contract', 'contract_size' => '50.00000000']);
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', [
                'open' => 5000,
                'high' => 5000,
                'low' => 5000,
                'close' => 5000,
                'ask_open' => 5000,
                'ask_high' => 5000,
                'ask_low' => 5000,
                'ask_close' => 5000,
                'bid_open' => 5000,
                'bid_high' => 5000,
                'bid_low' => 5000,
                'bid_close' => 5000,
            ]),
            $this->candle('2026-10-09 10:00:00', [
                'open' => 5010,
                'high' => 5015,
                'low' => 5005,
                'close' => 5010,
                'bid_open' => 5010,
                'bid_close' => 5010,
                'bid_low' => 5005,
                'bid_high' => 5015,
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 4900, 5200, 2),
            new StrategyDecision(StrategySignal::Close, null, null),
        ]));

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute(new SpecificPairTestConfig(
            'ES',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
        ));
        $order = $results->orders->at(0);

        $this->assertSame(100.0, $order->requestedPositionSize);
        $this->assertEqualsWithDelta(100.0, $order->positionSize, 0.000001);
        $this->assertSame('contract', $order->quantityUnit);
        $this->assertSame(50.0, $order->quantityMultiplier);
        $this->assertSame(1.0, $order->pnlMultiplier);
        $this->assertSame(10000.0, $order->riskAmount);
        $this->assertSame(1000.0, $order->profitLoss);
        $this->assertSame(11000.0, $results->endingCapital);
    }

    public function test_cfd_tick_value_and_quantity_step_drive_usd_pnl(): void
    {
        $pair = new MarketPair(['quantity_unit' => 'contract', 'contract_size' => '1.00000000']);
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', [
                'open' => 100,
                'high' => 100,
                'low' => 100,
                'close' => 100,
                'ask_open' => 100,
                'ask_high' => 100,
                'ask_low' => 100,
                'ask_close' => 100,
                'bid_open' => 100,
                'bid_high' => 100,
                'bid_low' => 100,
                'bid_close' => 100,
            ]),
            $this->candle('2026-10-09 10:00:00', [
                'open' => 101,
                'high' => 101,
                'low' => 101,
                'close' => 101,
                'bid_open' => 101,
                'bid_high' => 101,
                'bid_low' => 101,
                'bid_close' => 101,
            ]),
        ]));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 99, 103, 0.74),
            new StrategyDecision(StrategySignal::Close, null, null),
        ]));
        $specification = new CfdContractSpecification(
            contractSize: 1,
            tickSize: 0.25,
            tickValue: 12.5,
            minimumQuantity: 0.5,
            quantityStep: 0.25,
            initialMarginRate: 10,
        );

        $result = (new SpecificPairBacktestProcess($strategy))->execute(
            new SpecificPairTestConfig(
                'ES',
                'USD',
                new DateTimeImmutable('2026-10-09 00:00:00'),
                new DateTimeImmutable('2026-10-09 23:59:59'),
                false,
                false,
                initialCapital: 1000,
            ),
            $this->marketData($pair, $specification),
            new FundamentalDataCollection,
        );
        $order = $result->orders->at(0);

        $this->assertSame(0.5, $order->strategyQuantity);
        $this->assertSame(0.5, $order->positionSize);
        $this->assertSame(25.0, $order->profitLoss);
        $this->assertSame(25.0, $order->riskAmount);
        $this->assertSame(1025.0, $result->endingCapital);
    }

    public function test_entry_is_rejected_when_margin_exceeds_usd_capital_or_quantity_is_below_minimum(): void
    {
        foreach ([
            [
                'quantity' => 2,
                'specification' => new CfdContractSpecification(1, 1, 1, 1, 1, 100),
                'reason' => 'insufficient_initial_margin',
            ],
            [
                'quantity' => 0.5,
                'specification' => new CfdContractSpecification(1, 1, 1, 1, 1, 1),
                'reason' => 'below_minimum_quantity',
            ],
        ] as $case) {
            $pair = new MarketPair(['quantity_unit' => 'units']);
            $pair->setRelation('prices', new EloquentCollection([
                $this->candle('2026-10-09 09:00:00', ['ask_open' => 100]),
            ]));
            $strategy = Mockery::mock(Strategy::class);
            $strategy->shouldReceive('execute')->once()->andReturn(Vec::of(
                new StrategyDecision(StrategySignal::Long, 90, 120, $case['quantity']),
            ));

            $result = (new SpecificPairBacktestProcess($strategy))->execute(
                new SpecificPairTestConfig(
                    'EUR',
                    'USD',
                    new DateTimeImmutable('2026-10-09 00:00:00'),
                    new DateTimeImmutable('2026-10-09 23:59:59'),
                    false,
                    false,
                    initialCapital: 100,
                ),
                $this->marketData($pair, $case['specification']),
                new FundamentalDataCollection,
            );

            $decision = $result->decisions->at(0);
            $this->assertFalse($decision->entered);
            $this->assertSame('rejected', $decision->entryOrderStatus);
            $this->assertSame($case['reason'], $decision->entryRejectionReason);
            $this->assertTrue($result->orders->isEmpty());
        }
    }

    public function test_it_skips_inactive_candles_and_returns_only_active_decisions(): void
    {
        $candles = new EloquentCollection([
            $this->candle('2026-10-09 08:59:00'),
            $this->candle('2026-10-09 09:00:00'),
            $this->candle('2026-10-09 17:01:00'),
            $this->candle('2026-10-10 10:00:00'),
            $this->candle('2026-10-12 10:00:00'),
        ]);

        $pair = new MarketPair;
        $pair->setRelation('prices', $candles);

        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')
            ->once()
            ->with(
                'EUR',
                'USD',
                Mockery::on(
                    fn (DateTimeInterface $date): bool => $date == new DateTimeImmutable('2026-10-09 00:00:00')
                ),
                Mockery::on(
                    fn (DateTimeInterface $date): bool => $date == new DateTimeImmutable('2026-10-12 23:59:59')
                ),
                null,
                null,
            )
            ->andReturn($this->marketData($pair));

        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::None, null, null),
            new StrategyDecision(StrategySignal::None, null, null),
            new StrategyDecision(StrategySignal::None, null, null),
            new StrategyDecision(StrategySignal::None, null, null),
            new StrategyDecision(StrategySignal::None, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-12 23:59:59'),
            '09:00',
            '17:00',
            [6, 7],
        );

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute($config);

        $this->assertSame(14, $results->decisions->count());
        $this->assertSame('2026-10-09 09:00:00', $results->decisions->at(0)->candle->price_date->format('Y-m-d H:i:s'));
        $this->assertFalse($results->decisions->at(0)->entered);
        $this->assertSame('open', $results->decisions->at(0)->candle->intrabar_phase);
        $this->assertTrue($results->orders->isEmpty());
        $this->assertSame('2026-10-12 10:00:00', $results->decisions->at(7)->candle->price_date->format('Y-m-d H:i:s'));
        $this->assertSame('open', $results->decisions->at(7)->candle->intrabar_phase);
    }

    public function test_false_active_hours_allow_full_day_except_configured_days(): void
    {
        $candles = new EloquentCollection([
            $this->candle('2026-10-09 02:00:00'),
            $this->candle('2026-10-10 02:00:00'),
        ]);
        $pair = new MarketPair;
        $pair->setRelation('prices', $candles);

        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));

        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::None, null, null),
            new StrategyDecision(StrategySignal::None, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-10 23:59:59'),
            false,
            false,
            [6],
        );

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute($config);

        $this->assertSame(7, $results->decisions->count());
        $this->assertSame('2026-10-09 02:00:00', $results->decisions->at(0)->candle->price_date->format('Y-m-d H:i:s'));
    }

    public function test_it_tracks_the_price_closest_to_stop_loss_and_closes_orders_outside_active_hours(): void
    {
        $pair = new MarketPair;
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', [
                'ask_open' => 1.101,
                'bid_low' => 1.100,
                'bid_high' => 1.110,
            ]),
            $this->candle('2026-10-09 17:30:00', [
                'bid_close' => 1.096,
                'bid_low' => 1.095,
                'bid_high' => 1.105,
            ]),
            $this->candle('2026-10-09 18:00:00', [
                'bid_close' => 1.0905,
                'bid_low' => 1.089,
                'bid_high' => 1.100,
            ]),
        ]));

        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));

        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 1.09, 1.12, 1),
            new StrategyDecision(StrategySignal::None, null, null),
            new StrategyDecision(StrategySignal::None, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            '09:00',
            '17:00',
        );

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute($config);
        $order = $results->orders->at(0);

        $this->assertSame(7, $results->decisions->count());
        $this->assertSame('2026-10-09 09:00:00', $order->openDate);
        $this->assertSame('2026-10-09 18:00:00', $order->closeDate);
        $this->assertSame('stop_loss', $order->closeReason);
        $this->assertSame(1.101, $order->entryPrice);
        $this->assertSame(1.09, $order->closePrice);
        $this->assertSame([
            'price' => 1.089,
            'date' => '2026-10-09 18:00:00',
            'source' => 'bid_low',
            'distance' => 0.001,
        ], $order->closestToStopLoss->getOrElseThrow(new \LogicException)->toArray());
    }

    public function test_it_uses_generic_ohlc_and_close_when_bid_quotes_are_unavailable(): void
    {
        $pair = new MarketPair;
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', ['ask_open' => null]),
            $this->candle('2026-10-09 10:00:00', [
                'low' => 1.089,
                'close' => 1.088,
                'bid_low' => null,
                'bid_high' => null,
                'bid_close' => null,
            ]),
        ]));

        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));

        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 1.09, 1.12, 1),
            new StrategyDecision(StrategySignal::None, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
        );

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute($config);
        $order = $results->orders->at(0);

        $this->assertSame('stop_loss', $order->closeReason);
        $this->assertSame(1.1, $order->entryPrice);
        $this->assertSame('open', $order->entryPriceSource);
        $this->assertSame(1.09, $order->closePrice);
        $this->assertSame(
            'mid_low',
            $order->closestToStopLoss->getOrElseThrow(new \LogicException)->source->value,
        );
    }

    public function test_it_uses_generic_ohlc_and_close_when_ask_quotes_are_unavailable(): void
    {
        $pair = new MarketPair;
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', ['bid_open' => null]),
            $this->candle('2026-10-09 10:00:00', [
                'high' => 1.111,
                'close' => 1.112,
                'ask_high' => null,
                'ask_low' => null,
                'ask_close' => null,
            ]),
        ]));

        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));

        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Short, 1.11, 1.08, '9090.909090909091'),
            new StrategyDecision(StrategySignal::None, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
        );

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute($config);
        $order = $results->orders->at(0);

        $this->assertSame('stop_loss', $order->closeReason);
        $this->assertSame(1.11, $order->closePrice);
        $this->assertSame(
            'mid_high',
            $order->closestToStopLoss->getOrElseThrow(new \LogicException)->source->value,
        );
    }

    public function test_it_closes_short_orders_at_take_profit_and_honors_close_signals(): void
    {
        $pair = new MarketPair;
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', ['bid_open' => 1.099]),
            $this->candle('2026-10-09 10:00:00', [
                'ask_close' => 1.0805,
                'ask_high' => 1.095,
                'ask_low' => 1.079,
            ]),
            $this->candle('2026-10-09 11:00:00', ['ask_open' => 1.101]),
            $this->candle('2026-10-09 12:00:00', [
                'bid_close' => 1.105,
                'bid_low' => 1.100,
                'bid_high' => 1.110,
                'ask_close' => 1.105,
            ]),
        ]));

        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));

        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Short, 1.11, 1.08, '9090.909090909091'),
            new StrategyDecision(StrategySignal::None, null, null),
            new StrategyDecision(StrategySignal::Long, 1.09, 1.12, '9090.909090909091'),
            new StrategyDecision(StrategySignal::Close, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            '09:00',
            '17:00',
        );

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute($config);

        $this->assertSame(2, $results->orders->count());
        $firstOrder = $results->orders->at(0);
        $secondOrder = $results->orders->at(1);
        $this->assertSame('take_profit', $firstOrder->closeReason);
        $this->assertSame('2026-10-09 10:00:00', $firstOrder->closeDate);
        $this->assertSame([
            'price' => 1.079,
            'date' => '2026-10-09 10:00:00',
            'source' => 'ask_low',
            'distance' => 0.001,
        ], $firstOrder->closestToTakeProfit->getOrElseThrow(new \LogicException)->toArray());
        $this->assertEqualsWithDelta(100.0, $firstOrder->riskAmount, 0.000001);
        $this->assertEqualsWithDelta(100 / 0.011, $firstOrder->positionSize, 0.000001);
        $this->assertSame(1.08, $firstOrder->closePrice);
        $this->assertEqualsWithDelta(172.7272727, $firstOrder->profitLoss, 0.000001);
        $this->assertEqualsWithDelta(10172.7272727, $firstOrder->capitalAfterClose, 0.000001);
        $this->assertSame('close', $secondOrder->closeReason);
        $this->assertSame('2026-10-09 12:00:00', $secondOrder->closeDate);
        $this->assertSame(1.1, $secondOrder->closePrice);
        $this->assertSame('bid_open', $secondOrder->exitFills->at(0)->source);
        $this->assertEqualsWithDelta($firstOrder->riskAmount, $secondOrder->riskAmount, 0.000001);
        $this->assertEqualsWithDelta(
            $firstOrder->capitalAfterClose + $secondOrder->profitLoss,
            $results->endingCapital,
            0.000001,
        );
    }

    public function test_it_applies_adverse_slippage_to_entry_and_exit_without_reapplying_spread(): void
    {
        $pair = new MarketPair;
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', [
                'ask_open' => 1.1,
                'bid_open' => 1.1,
            ]),
            $this->candle('2026-10-09 10:00:00', [
                'bid_low' => 0.99,
                'bid_close' => 1.05,
                'low' => 0.99,
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 1000),
            new StrategyDecision(StrategySignal::None, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
            slippage: new FixedSlippageConfig(enabled: true, pips: 1),
        );

        $order = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))
            ->execute($config)->orders->at(0);

        $this->assertEqualsWithDelta(1.1001, $order->entryPrice, 0.0000001);
        $this->assertEqualsWithDelta(0.9999, $order->closePrice, 0.0000001);
        $this->assertSame('ask_open', $order->entryPriceSource);
        $this->assertSame('stop_loss', $order->closeReason);
    }

    public function test_it_reverses_slippage_sides_for_short_entry_and_exit(): void
    {
        $pair = new MarketPair;
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', ['bid_open' => 1.1]),
            $this->candle('2026-10-09 10:00:00', [
                'ask_high' => 1.21,
                'ask_close' => 1.15,
                'high' => 1.21,
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Short, 1.2, 1.0, 1),
            new StrategyDecision(StrategySignal::None, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
            slippage: new FixedSlippageConfig(enabled: true, pips: 1),
        );

        $order = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))
            ->execute($config)->orders->at(0);

        $this->assertEqualsWithDelta(1.0999, $order->entryPrice, 0.0000001);
        $this->assertEqualsWithDelta(1.2001, $order->closePrice, 0.0000001);
        $this->assertSame('stop_loss', $order->closeReason);
    }

    public function test_dynamic_slippage_uses_each_actual_partial_fill_quantity_and_candle_volume(): void
    {
        $order = $this->runBacktest(
            [
                $this->candle('2026-10-09 09:00:00', ['volume' => 100, 'volume_type' => 'traded']),
                $this->candle('2026-10-09 10:00:00', ['volume' => 400, 'volume_type' => 'traded']),
            ],
            [
                new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 100),
                new StrategyDecision(StrategySignal::None, null, null),
            ],
            slippage: new FixedSlippageConfig(
                enabled: true,
                mode: SlippageMode::Dynamic,
                volumeImpactFactor: 1,
                maximumSlippage: 10,
            ),
            partialFill: new PartialFillConfig(
                enabled: true,
                mode: PartialFillMode::Volume,
                maxParticipationRate: 0.5,
            ),
        )->orders->first();

        $this->assertSame([7.142857145, 7.142857145, 7.142857145, 7.142857145, 7.142857145, 7.142857145, 7.142857145, 28.57142857, 21.428571415000032], $order->entryFills->map(
            static fn ($fill): float => $fill->quantity,
        )->toArray());
        $this->assertEqualsWithDelta(1.100070710678, $order->entryFills->at(0)->price, 0.000000001);
        $this->assertEqualsWithDelta(1.100070710678, $order->entryFills->at(7)->price, 0.000000001);
        $this->assertEqualsWithDelta(1.100061237244, $order->entryFills->at(8)->price, 0.000000001);
        $this->assertEqualsWithDelta(100.0, $order->positionSize, 0.000001);
        $this->assertSame(0.0, $order->remainingEntryQuantity);
    }

    public function test_dynamic_slippage_uses_each_actual_partial_exit_quantity_and_candle_volume(): void
    {
        $order = $this->runBacktest(
            [
                $this->candle('2026-10-09 09:00:00', ['volume' => 100, 'volume_type' => 'traded']),
                $this->candle('2026-10-09 10:00:00', ['volume' => 100, 'volume_type' => 'traded']),
                $this->candle('2026-10-09 11:00:00', ['volume' => 100, 'volume_type' => 'traded']),
                $this->candle('2026-10-09 12:00:00', ['volume' => 400, 'volume_type' => 'traded']),
            ],
            [
                new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 100),
                new StrategyDecision(StrategySignal::Close, null, null),
                new StrategyDecision(StrategySignal::None, null, null),
                new StrategyDecision(StrategySignal::None, null, null),
            ],
            slippage: new FixedSlippageConfig(
                enabled: true,
                mode: SlippageMode::Dynamic,
                volumeImpactFactor: 1,
                maximumSlippage: 10,
            ),
            partialFill: new PartialFillConfig(
                enabled: true,
                mode: PartialFillMode::Volume,
                maxParticipationRate: 0.5,
            ),
        )->orders->first();

        $exitFillQuantities = $order->exitFills->map(
            static fn ($fill): float => $fill->quantity,
        )->toArray();
        $this->assertCount(8, $exitFillQuantities);
        $this->assertEqualsWithDelta(57.14285716, array_sum($exitFillQuantities), 0.000001);
        $this->assertEqualsWithDelta(1.099929289322, $order->exitFills->at(0)->price, 0.000000001);
        $this->assertEqualsWithDelta(1.099929289322, $order->exitFills->at(7)->price, 0.000000001);
        $this->assertEqualsWithDelta(57.14285716, $order->closedPositionSize, 0.000001);
        $this->assertSame(0.0, $order->remainingPositionSize);
    }

    public function test_it_retries_entry_and_exit_fills_and_charges_per_order_commission_once_per_side(): void
    {
        $pair = new MarketPair;
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00', ['ask_open' => 1.1]),
            $this->candle('2026-10-09 10:00:00', [
                'ask_open' => 1.12,
                'high' => 1.15,
                'low' => 1.11,
                'bid_high' => 1.15,
                'bid_low' => 1.11,
            ]),
            $this->candle('2026-10-09 11:00:00', [
                'bid_close' => 1.01,
                'bid_low' => 0.99,
                'bid_high' => 1.15,
            ]),
            $this->candle('2026-10-09 12:00:00', [
                'bid_close' => 1.02,
                'bid_low' => 1.005,
                'bid_high' => 1.15,
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 1000),
            new StrategyDecision(StrategySignal::None, null, null),
            new StrategyDecision(StrategySignal::None, null, null),
            new StrategyDecision(StrategySignal::None, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
            partialFill: new PartialFillConfig(enabled: true, ratio: 0.5),
            tradeCosts: new TradeCostConfig(
                enabled: true,
                components: [
                    'commission' => new TradeCostComponentConfig(true, 'per_order', 2),
                ],
            ),
        );

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute($config);
        $order = $results->orders->at(0);

        $this->assertEqualsWithDelta(1000, $order->requestedPositionSize, 0.000001);
        $this->assertEqualsWithDelta(1000, $order->positionSize, 0.000001);
        $this->assertEqualsWithDelta(1.11, $order->entryPrice, 0.000001);
        $this->assertEqualsWithDelta(110, $order->riskAmount, 0.000001);
        $this->assertEqualsWithDelta(100, $order->requestedRiskAmount, 0.000001);
        $this->assertEqualsWithDelta(1000, $order->closedPositionSize, 0.000001);
        $this->assertEqualsWithDelta(1.0, $order->closePrice, 0.000001);
        $this->assertEqualsWithDelta(-114, $order->profitLoss, 0.000001);
        $this->assertEqualsWithDelta(9886, $results->endingCapital, 0.000001);
        $this->assertEqualsWithDelta(4, $order->tradeCostTotals['commission'], 0.000001);
        $this->assertCount(2, $order->entryFills);
        $this->assertCount(2, $order->exitFills);
    }

    public function test_volume_fills_cap_entry_and_exit_at_the_smaller_requested_quantity(): void
    {
        $result = $this->runBacktest(
            [
                $this->candle('2026-10-09 09:00:00', ['volume' => 100, 'volume_type' => 'traded']),
                $this->candle('2026-10-09 10:00:00', ['volume' => 100, 'volume_type' => 'traded']),
            ],
            [
                new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 40),
                new StrategyDecision(StrategySignal::Close, null, null),
            ],
            partialFill: new PartialFillConfig(
                enabled: true,
                mode: PartialFillMode::Volume,
                maxParticipationRate: 0.5,
            ),
        );
        $order = $result->orders->first();

        $this->assertEqualsWithDelta(40.0, $order->positionSize, 0.000001);
        $this->assertEqualsWithDelta(40.0, $order->closedPositionSize, 0.000001);
        $this->assertEqualsWithDelta(1.0, $order->jsonSerialize()['entry_fill_ratio'], 0.000001);
        $this->assertEqualsWithDelta(1.0, $order->jsonSerialize()['exit_fill_ratio'], 0.000001);
        $this->assertSame(6, $order->entryFills->count());
        $this->assertSame('partially_filled', $order->entryFills->first()->toArray()['status']);
        $this->assertSame('filled', $order->entryFills->last()->toArray()['status']);
        $this->assertSame(40.0, $order->entryFills->first()->toArray()['requested_quantity']);
        $this->assertSame(6, $order->exitFills->count());
        $this->assertSame('partially_filled', $order->exitFills->first()->toArray()['status']);
        $this->assertSame('filled', $order->exitFills->last()->toArray()['status']);
    }

    public function test_volume_capacity_carries_remaining_entry_quantity_across_candles(): void
    {
        $result = $this->runBacktest(
            [
                $this->candle('2026-10-09 09:00:00', ['volume' => 60, 'volume_type' => 'traded']),
                $this->candle('2026-10-09 10:00:00', ['volume' => 40, 'volume_type' => 'traded']),
                $this->candle('2026-10-09 11:00:00', ['volume' => 20, 'volume_type' => 'traded']),
            ],
            [
                new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 100),
                new StrategyDecision(StrategySignal::None, null, null),
                new StrategyDecision(StrategySignal::None, null, null),
            ],
            partialFill: new PartialFillConfig(
                enabled: true,
                mode: PartialFillMode::Volume,
                maxParticipationRate: 0.5,
            ),
        );
        $order = $result->orders->first();

        $entryFillQuantities = $order->entryFills->map(
            static fn ($fill): float => $fill->quantity,
        )->toArray();
        $this->assertCount(3 * count(IntrabarPhase::cases()), $entryFillQuantities);
        $this->assertEqualsWithDelta(60.0, array_sum($entryFillQuantities), 0.000001);
        $this->assertEqualsWithDelta(60.0 / (2 * count(IntrabarPhase::cases())), max($entryFillQuantities), 0.000001);
        $this->assertEqualsWithDelta(60.0, $order->positionSize, 0.000001);
        $this->assertEqualsWithDelta(40.0, $order->remainingEntryQuantity, 0.000001);
        $this->assertSame('partially_filled', $order->entryStatus());
        $this->assertLessThanOrEqual($order->requestedPositionSize, $order->positionSize);
    }

    public function test_volume_capacity_uses_contract_size_to_normalize_lot_orders(): void
    {
        $order = $this->runBacktest(
            [$this->candle('2026-10-09 09:00:00', ['volume' => 1000, 'volume_type' => 'traded'])],
            [new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 2)],
            partialFill: new PartialFillConfig(
                enabled: true,
                mode: PartialFillMode::Volume,
                maxParticipationRate: 0.5,
            ),
            quantityUnit: 'lot',
            contractSize: '1000',
        )->orders->first();

        $this->assertSame(2000.0, $order->requestedPositionSize);
        $this->assertEqualsWithDelta(500.0, $order->positionSize, 0.000001);
        $this->assertEqualsWithDelta(1500.0, $order->remainingEntryQuantity, 0.000001);
    }

    public function test_zero_and_missing_volume_leave_entry_quantity_pending(): void
    {
        foreach ([
            ['volume' => 0, 'volume_type' => 'traded'],
            ['volume' => null, 'volume_type' => null],
        ] as $volume) {
            $order = $this->runBacktest(
                [$this->candle('2026-10-09 09:00:00', $volume)],
                [new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 100)],
                partialFill: new PartialFillConfig(
                    enabled: true,
                    mode: PartialFillMode::Volume,
                    maxParticipationRate: 0.5,
                ),
            )->orders->first();

            $this->assertSame(0.0, $order->positionSize);
            $this->assertSame(100.0, $order->remainingEntryQuantity);
            $this->assertSame('pending', $order->entryStatus());
            $this->assertTrue($order->entryFills->isEmpty());
        }
    }

    public function test_partial_entry_and_exit_share_each_candles_volume_budget(): void
    {
        $order = $this->runBacktest(
            [
                $this->candle('2026-10-09 09:00:00', ['volume' => 50, 'volume_type' => 'traded']),
                $this->candle('2026-10-09 10:00:00', ['volume' => 60, 'volume_type' => 'traded']),
                $this->candle('2026-10-09 11:00:00', ['volume' => 40, 'volume_type' => 'traded']),
                $this->candle('2026-10-09 12:00:00', ['volume' => 100, 'volume_type' => 'traded']),
            ],
            [
                new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 100),
                new StrategyDecision(StrategySignal::Close, null, null),
                new StrategyDecision(StrategySignal::None, null, null),
                new StrategyDecision(StrategySignal::None, null, null),
            ],
            partialFill: new PartialFillConfig(
                enabled: true,
                mode: PartialFillMode::Volume,
                maxParticipationRate: 0.5,
            ),
        )->orders->first();

        $entryFillQuantities = $order->entryFills->map(
            static fn ($fill): float => $fill->quantity,
        )->toArray();
        $exitFillQuantities = $order->exitFills->map(
            static fn ($fill): float => $fill->quantity,
        )->toArray();
        $expectedFilledQuantity = 25.0 + 30.0 / count(IntrabarPhase::cases());
        $this->assertEqualsWithDelta($expectedFilledQuantity, array_sum($entryFillQuantities), 0.000001);
        $this->assertEqualsWithDelta(array_sum($entryFillQuantities), array_sum($exitFillQuantities), 0.000001);
        $this->assertLessThanOrEqual(30.0 / count(IntrabarPhase::cases()), max($entryFillQuantities));
        $this->assertLessThanOrEqual(30.0 / count(IntrabarPhase::cases()), max($exitFillQuantities));
        $this->assertEqualsWithDelta($expectedFilledQuantity, $order->positionSize, 0.000001);
        $this->assertEqualsWithDelta($expectedFilledQuantity, $order->closedPositionSize, 0.000001);
        $this->assertSame(0.0, $order->remainingPositionSize);
        $this->assertSame('filled', $order->exitStatus());
        $this->assertLessThanOrEqual($order->positionSize, $order->closedPositionSize);
    }

    public function test_volume_fill_accepts_participation_boundaries_and_rejects_bad_volume(): void
    {
        $zeroParticipation = $this->runBacktest(
            [$this->candle('2026-10-09 09:00:00', ['volume' => 100, 'volume_type' => 'traded'])],
            [new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 100)],
            partialFill: new PartialFillConfig(
                enabled: true,
                mode: PartialFillMode::Volume,
                maxParticipationRate: 0,
            ),
        )->orders->first();
        $fullParticipation = $this->runBacktest(
            [$this->candle('2026-10-09 09:00:00', ['volume' => 100, 'volume_type' => 'traded'])],
            [new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 100)],
            partialFill: new PartialFillConfig(
                enabled: true,
                mode: PartialFillMode::Volume,
                maxParticipationRate: 1,
            ),
        )->orders->first();

        $this->assertSame(0.0, $zeroParticipation->positionSize);
        $this->assertEqualsWithDelta(100.0, $fullParticipation->positionSize, 0.000001);
        $this->assertLessThanOrEqual(100.0, $fullParticipation->positionSize);

        $this->expectException(\UnexpectedValueException::class);
        $this->runBacktest(
            [$this->candle('2026-10-09 09:00:00', ['volume' => -1, 'volume_type' => 'traded'])],
            [new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 100)],
            partialFill: new PartialFillConfig(
                enabled: true,
                mode: PartialFillMode::Volume,
                maxParticipationRate: 0.5,
            ),
        );
    }

    public function test_tick_volume_is_never_used_as_traded_liquidity(): void
    {
        $this->expectException(\UnexpectedValueException::class);
        $this->runBacktest(
            [$this->candle('2026-10-09 09:00:00', ['volume' => 1000, 'volume_type' => 'tick'])],
            [new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 100)],
            partialFill: new PartialFillConfig(
                enabled: true,
                mode: PartialFillMode::Volume,
                maxParticipationRate: 0.5,
            ),
        );
    }

    public function test_unsupported_candle_volume_type_is_rejected(): void
    {
        $this->expectException(\UnexpectedValueException::class);
        $this->runBacktest(
            [$this->candle('2026-10-09 09:00:00', ['volume' => 100, 'volume_type' => 'unknown'])],
            [new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 100)],
            partialFill: new PartialFillConfig(
                enabled: true,
                mode: PartialFillMode::Volume,
                maxParticipationRate: 0.5,
            ),
        );
    }

    public function test_cancel_policy_records_unfilled_entry_and_exit_quantities(): void
    {
        $pair = new MarketPair;
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00'),
            $this->candle('2026-10-09 10:00:00', [
                'bid_close' => 1.05,
                'bid_low' => 0.99,
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 1000),
            new StrategyDecision(StrategySignal::None, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
            partialFill: new PartialFillConfig(enabled: true, ratio: 0.5, unfilledOrderPolicy: UnfilledOrderPolicy::Cancel),
        );

        $order = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))
            ->execute($config)->orders->at(0);

        $this->assertEqualsWithDelta(500, $order->positionSize, 0.000001);
        $this->assertEqualsWithDelta(500, $order->cancelledEntryQuantity, 0.000001);
        $this->assertEqualsWithDelta(250, $order->closedPositionSize, 0.000001);
        $this->assertEqualsWithDelta(250, $order->remainingPositionSize, 0.000001);
        $this->assertEqualsWithDelta(250, $order->cancelledExitQuantity, 0.000001);
        $this->assertNull($order->closeDate);
    }

    public function test_keep_policy_does_not_fill_entry_remainder_after_history_ends(): void
    {
        $pair = new MarketPair;
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00'),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 1000),
        ]));
        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
            partialFill: new PartialFillConfig(enabled: true, ratio: 0.5),
        );

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute($config);
        $order = $results->orders->at(0);

        $this->assertEqualsWithDelta(500, $order->positionSize, 0.000001);
        $this->assertEqualsWithDelta(500, $order->remainingEntryQuantity, 0.000001);
        $this->assertTrue($order->exitFills->isEmpty());
        $this->assertNull($order->closeDate);
        $this->assertSame(10000.0, $results->endingCapital);
    }

    public function test_keep_policy_books_only_filled_exit_quantity_when_history_ends(): void
    {
        $pair = new MarketPair;
        $pair->setRelation('prices', new EloquentCollection([
            $this->candle('2026-10-09 09:00:00'),
            $this->candle('2026-10-09 10:00:00', [
                'bid_close' => 1.05,
                'bid_low' => 0.99,
            ]),
        ]));
        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray([
            new StrategyDecision(StrategySignal::Long, 1.0, 1.2, 1000),
            new StrategyDecision(StrategySignal::None, null, null),
        ]));
        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-09 23:59:59'),
            false,
            false,
            partialFill: new PartialFillConfig(enabled: true, ratio: 0.5),
        );

        $results = (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))->execute($config);
        $order = $results->orders->at(0);

        $this->assertSame([0.5, 0.5, 'keep'], [
            $config->partialFill->ratio,
            $order->exitFills->at(0)->quantity / $order->positionSize,
            $config->partialFill->unfilledOrderPolicy->value,
        ]);
        $this->assertEqualsWithDelta(500, $order->closedPositionSize, 0.000001);
        $this->assertEqualsWithDelta(500, $order->remainingPositionSize, 0.000001);
        $this->assertEqualsWithDelta(-50, $order->realizedProfitLoss, 0.000001);
        $this->assertNull($order->profitLoss);
        $this->assertEqualsWithDelta(9950, $results->endingCapital, 0.000001);
    }

    public function test_buy_limit_waits_for_a_later_candle_and_fills_at_the_limit(): void
    {
        $result = $this->runBacktest(
            [
                $this->candle('2026-10-09 09:00:00', ['open' => 100, 'ask_low' => 98]),
                $this->candle('2026-10-09 10:00:00', ['open' => 100, 'ask_low' => 98, 'ask_high' => 102]),
                $this->candle('2026-10-09 11:00:00', ['open' => 100, 'close' => 100]),
            ],
            [
                new StrategyDecision(StrategySignal::Long, 95, 110, 1, limitPrice: 99),
                new StrategyDecision(StrategySignal::None, null, null),
                new StrategyDecision(StrategySignal::Close, null, null),
            ],
        );

        $order = $result->orders->at(0);
        $this->assertSame('2026-10-09 09:00:00', $order->openDate);
        $this->assertSame(99.0, $order->entryPrice);
        $this->assertSame('ask_low', $order->entryPriceSource);
        $this->assertSame(99.0, $order->requestedEntryPrice);
        $this->assertSame('filled', $result->decisions->at(0)->entryOrderStatus);
        $this->assertSame(99.0, $result->decisions->at(0)->entryLimitPrice);
    }

    public function test_sell_limit_fills_when_bid_high_reaches_its_limit(): void
    {
        $result = $this->runBacktest(
            [
                $this->candle('2026-10-09 09:00:00', ['open' => 100]),
                $this->candle('2026-10-09 10:00:00', ['open' => 100, 'bid_high' => 102]),
            ],
            [
                new StrategyDecision(StrategySignal::Short, 105, 90, 1, limitPrice: 101),
                new StrategyDecision(StrategySignal::None, null, null),
            ],
        );

        $order = $result->orders->at(0);
        $this->assertSame(StrategySignal::Short->value, $order->signal);
        $this->assertSame(101.0, $order->entryPrice);
        $this->assertSame('bid_midpoint', $order->entryPriceSource);
        $this->assertSame('filled', $result->decisions->at(0)->entryOrderStatus);
    }

    public function test_unfilled_limit_remains_pending_and_does_not_create_a_position(): void
    {
        $result = $this->runBacktest(
            [
                $this->candle('2026-10-09 09:00:00', ['open' => 100, 'ask_low' => 99.5]),
                $this->candle('2026-10-09 10:00:00', ['open' => 100, 'ask_low' => 99.5]),
            ],
            [
                new StrategyDecision(StrategySignal::Long, 95, 110, 1, limitPrice: 99),
                new StrategyDecision(StrategySignal::None, null, null),
            ],
            tradeCosts: new TradeCostConfig(
                enabled: true,
                components: [
                    'commission' => new TradeCostComponentConfig(true, 'per_order', 5),
                ],
            ),
        );

        $this->assertTrue($result->orders->isEmpty());
        $this->assertSame('pending', $result->decisions->at(0)->entryOrderStatus);
        $this->assertSame(10000.0, $result->endingCapital);
    }

    public function test_limit_gap_fill_respects_the_limit_after_slippage(): void
    {
        $result = $this->runBacktest(
            [
                $this->candle('2026-10-09 09:00:00', ['open' => 100]),
                $this->candle('2026-10-09 10:00:00', ['open' => 97, 'ask_open' => 97, 'ask_low' => 95]),
            ],
            [
                new StrategyDecision(StrategySignal::Long, 90, 110, 1, limitPrice: 99),
                new StrategyDecision(StrategySignal::None, null, null),
            ],
            slippage: new FixedSlippageConfig(enabled: true, pips: 3, pipSize: 1),
        );

        $order = $result->orders->at(0);
        $this->assertSame(99.0, $order->entryPrice);
        $this->assertSame('ask_open', $order->entryPriceSource);
    }

    public function test_exit_signal_cancels_a_limit_that_has_not_filled(): void
    {
        $result = $this->runBacktest(
            [
                $this->candle('2026-10-09 09:00:00', ['open' => 100]),
                $this->candle('2026-10-09 10:00:00', ['open' => 100, 'ask_low' => 99.5]),
            ],
            [
                new StrategyDecision(StrategySignal::Long, 95, 110, 1, limitPrice: 99),
                new StrategyDecision(StrategySignal::Close, null, null),
            ],
        );

        $this->assertTrue($result->orders->isEmpty());
        $this->assertSame('cancelled', $result->decisions->at(0)->entryOrderStatus);
    }

    public function test_partial_limit_fill_charges_fees_only_on_filled_quantity_and_does_not_duplicate(): void
    {
        $result = $this->runBacktest(
            [
                $this->candle('2026-10-09 09:00:00', ['open' => 100]),
                $this->candle('2026-10-09 10:00:00', ['open' => 100, 'ask_low' => 98]),
                $this->candle('2026-10-09 11:00:00', ['open' => 100, 'ask_low' => 99.5]),
            ],
            [
                new StrategyDecision(StrategySignal::Long, 95, 110, 1, limitPrice: 99),
                new StrategyDecision(StrategySignal::None, null, null),
                new StrategyDecision(StrategySignal::None, null, null),
            ],
            tradeCosts: new TradeCostConfig(
                enabled: true,
                components: [
                    'commission' => new TradeCostComponentConfig(true, 'per_quantity', 0.1),
                ],
            ),
            partialFill: new PartialFillConfig(enabled: true, ratio: 0.5),
        );

        $this->assertSame(1, $result->orders->count());
        $this->assertSame(0.5, $result->orders->at(0)->positionSize);
        $this->assertSame(0.5, $result->orders->at(0)->remainingEntryQuantity);
        $this->assertSame(0.05, $result->orders->at(0)->tradeCostTotals['commission']);
        $this->assertSame('partially_filled', $result->decisions->at(0)->entryOrderStatus);
    }

    public function test_limit_filled_position_uses_existing_stop_loss_exit_logic(): void
    {
        $result = $this->runBacktest(
            [
                $this->candle('2026-10-09 09:00:00', ['open' => 100]),
                $this->candle('2026-10-09 10:00:00', ['open' => 100, 'ask_low' => 98]),
                $this->candle('2026-10-09 11:00:00', ['open' => 94, 'bid_low' => 93]),
            ],
            [
                new StrategyDecision(StrategySignal::Long, 95, 110, 1, limitPrice: 99),
                new StrategyDecision(StrategySignal::None, null, null),
                new StrategyDecision(StrategySignal::None, null, null),
            ],
        );

        $order = $result->orders->at(0);
        $this->assertSame('stop_loss', $order->closeReason);
        $this->assertSame('2026-10-09 11:00:00', $order->closeDate);
    }

    /**
     * @param  array<string, int|float|string|null>  $attributes
     */
    private function candle(string $timestamp, array $attributes = []): MarketPrice
    {
        $open = (float) ($attributes['open'] ?? 1.1);
        $close = (float) ($attributes['close'] ?? $open);
        $high = (float) ($attributes['high'] ?? $open);
        $low = (float) ($attributes['low'] ?? $open);

        return new MarketPrice([
            'price_date' => $timestamp,
            'open' => $open,
            'close' => $close,
            'high' => $high,
            'low' => $low,
            'bid_open' => $open,
            'bid_high' => $high,
            'bid_low' => $low,
            'bid_close' => $close,
            'ask_open' => $open,
            'ask_high' => $high,
            'ask_low' => $low,
            'ask_close' => $close,
            ...$attributes,
        ]);
    }

    /**
     * @param  list<MarketPrice>  $candles
     * @param  list<StrategyDecision>  $decisions
     */
    private function runBacktest(
        array $candles,
        array $decisions,
        ?TradeCostConfig $tradeCosts = null,
        ?FixedSlippageConfig $slippage = null,
        ?PartialFillConfig $partialFill = null,
        string $quantityUnit = 'units',
        string $contractSize = '1',
    ): SpecificPairBacktestResult {
        $pair = new MarketPair([
            'quantity_unit' => $quantityUnit,
            'contract_size' => $contractSize,
        ]);
        $pair->setRelation('prices', new EloquentCollection($candles));

        $repository = Mockery::mock(MarketPairRepository::class);
        $repository->shouldReceive('findWithPricesBetween')->once()->andReturn($this->marketData($pair));
        $strategy = Mockery::mock(Strategy::class);
        $strategy->shouldReceive('execute')->once()->andReturn(Vec::fromArray($decisions));

        $config = new SpecificPairTestConfig(
            'EUR',
            'USD',
            new DateTimeImmutable('2026-10-09 00:00:00'),
            new DateTimeImmutable('2026-10-10 23:59:59'),
            false,
            false,
            slippage: $slippage ?? new FixedSlippageConfig,
            partialFill: $partialFill ?? new PartialFillConfig,
            tradeCosts: $tradeCosts ?? new TradeCostConfig,
        );

        return (new RunSpecificPairBacktestAction($repository, new SpecificPairBacktestProcess($strategy), app(LoadFundamentalDataForBacktestAction::class), app(LoadMarketPairCashFlowsForBacktestAction::class)))
            ->execute($config);
    }

    private function marketData(
        MarketPair $pair,
        ?CfdContractSpecification $contractSpecification = null,
    ): MarketPairMarketData {
        $quantityUnit = MarketPairQuantityUnit::tryFrom($pair->quantity_unit ?? 'units');
        if ($quantityUnit === null) {
            throw new \UnexpectedValueException('Unsupported test market-pair quantity unit.');
        }

        return new MarketPairMarketData(
            candles: Vec::fromArray($pair->prices->all()),
            quantityUnit: $quantityUnit,
            contractSize: is_numeric($pair->contract_size) ? (string) $pair->contract_size : '1',
            contractSpecification: $contractSpecification ?? new CfdContractSpecification(
                contractSize: is_numeric($pair->contract_size) ? (float) $pair->contract_size : 1.0,
                tickSize: 1.0,
                tickValue: $quantityUnit === MarketPairQuantityUnit::Units
                    ? 1.0
                    : (is_numeric($pair->contract_size) ? (float) $pair->contract_size : 1.0),
                minimumQuantity: 0.00000001,
                quantityStep: 0.00000001,
                initialMarginRate: 0.00000001,
            ),
        );
    }
}
