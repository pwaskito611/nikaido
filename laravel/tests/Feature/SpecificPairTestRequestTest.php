<?php

declare(strict_types=1);

namespace Tests\Feature;

use App\Feature\Backtest\Action\RunSpecificPairBacktestAction;
use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\Backtest\Data\BacktestDecision;
use App\Feature\Backtest\Data\BacktestExecutionConfiguration;
use App\Feature\Backtest\Data\SpecificPairBacktestResult;
use App\Feature\MarketPairs\Model\MarketPair;
use App\Feature\MarketPrice\Model\MarketPrice;
use App\Feature\MarketTypes\Model\MarketType;
use App\Feature\Timeframes\Model\TimeframeType;
use Exact\Collection\Vec;
use Exact\Type\Option\Option;
use Illuminate\Foundation\Testing\RefreshDatabase;
use Mockery;
use Nikaido\Strategy\Enums\StrategySignal;
use Tests\TestCase;

class SpecificPairTestRequestTest extends TestCase
{
    use RefreshDatabase;

    public function test_it_sends_ids_and_execution_configuration_to_the_backtest_action(): void
    {
        [$pair, $timeframe] = $this->createPairAndTimeframe();
        $action = Mockery::mock(RunSpecificPairBacktestAction::class);
        $action->shouldReceive('execute')
            ->once()
            ->with(Mockery::on(
                fn (SpecificPairTestConfig $config): bool => $config->marketPairId === $pair->id
                    && $config->timeframeTypeId === $timeframe->id
                    && $config->includeCashFlows
                    && $config->slippage->mode->value === 'dynamic'
                    && $config->partialFill->mode->value === 'volume',
            ))
            ->andReturnUsing(fn (SpecificPairTestConfig $config): SpecificPairBacktestResult => $this->resultFor($config));
        $this->app->instance(RunSpecificPairBacktestAction::class, $action);

        $this->postJson('/api/engine/specific-pair-test', [
            'base' => 'EUR',
            'quote' => 'USD',
            'market_pair_id' => $pair->id,
            'timeframe_type_id' => $timeframe->id,
            'from' => '2026-10-09 00:00:00',
            'to' => '2026-10-09 23:59:59',
            'active_from' => false,
            'active_until' => false,
            'include_cash_flows' => true,
            'slippage_enabled' => true,
            'slippage_mode' => 'dynamic',
            'slippage_direction' => 'random',
            'base_slippage' => 0.5,
            'volatility_factor' => 0.25,
            'volume_impact_factor' => 2,
            'spread_factor' => 0.75,
            'maximum_slippage' => 8,
            'partial_fill_enabled' => true,
            'partial_fill_mode' => 'volume',
            'max_participation_rate' => 0.25,
            'volume_source' => 'traded_volume',
            'execution_volume_period' => 'candle',
        ])
            ->assertOk()
            ->assertJsonCount(7, 'data')
            ->assertJsonPath('data.0.signal', 'none')
            ->assertJsonPath('execution_config.slippage_mode', 'dynamic')
            ->assertJsonPath('execution_config.slippage_direction', 'random')
            ->assertJsonPath('execution_config.partial_fill_mode', 'volume')
            ->assertJsonPath('execution_config.include_cash_flows', true)
            ->assertJsonPath('order_history', []);
    }

    public function test_it_requires_pair_and_timeframe_ids_before_running_native_backtest(): void
    {
        $this->postJson('/api/engine/specific-pair-test', [
            'base' => 'EUR',
            'quote' => 'USD',
            'from' => '2026-10-09 00:00:00',
            'to' => '2026-10-09 23:59:59',
            'active_from' => false,
            'active_until' => false,
        ])
            ->assertUnprocessable()
            ->assertJsonValidationErrors(['market_pair_id', 'timeframe_type_id']);
    }

    public function test_it_rejects_invalid_time_and_execution_configuration(): void
    {
        [$pair, $timeframe] = $this->createPairAndTimeframe();

        $this->postJson('/api/engine/specific-pair-test', [
            'base' => 'EUR',
            'quote' => 'USD',
            'market_pair_id' => $pair->id,
            'timeframe_type_id' => $timeframe->id,
            'from' => '2026-10-09 00:00:00',
            'to' => '2026-10-09 23:59:59',
            'active_from' => '25:00',
            'active_until' => false,
            'slippage_enabled' => true,
            'slippage_pips' => -1,
            'partial_fill_enabled' => true,
            'partial_fill_ratio' => 0,
            'trade_costs' => [
                'enabled' => true,
                'commission' => [
                    'enabled' => true,
                    'method' => 'unsupported',
                    'rate' => -0.25,
                ],
            ],
        ])
            ->assertUnprocessable()
            ->assertJsonValidationErrors([
                'active_from',
                'slippage_pips',
                'partial_fill_ratio',
                'trade_costs.commission.method',
                'trade_costs.commission.rate',
            ]);
    }

    private function createPairAndTimeframe(): array
    {
        $marketType = MarketType::create(['name' => 'Forex']);
        $pair = MarketPair::create([
            'market_type_id' => $marketType->id,
            'base' => 'EUR',
            'quote' => 'USD',
            'quantity_unit' => 'units',
            'contract_size' => '1',
            'tick_size' => '0.0001',
            'tick_value' => '1',
            'minimum_quantity' => '0.00000001',
            'quantity_step' => '0.00000001',
            'initial_margin_rate' => '0.01',
        ]);
        $timeframe = TimeframeType::create(['name' => '1m']);

        return [$pair, $timeframe];
    }

    private function resultFor(SpecificPairTestConfig $config): SpecificPairBacktestResult
    {
        $candle = new MarketPrice;
        $candle->setRawAttributes(['id' => 1, 'price_date' => '2026-10-09 09:00:00'], true);
        $decisions = [];
        for ($index = 0; $index < 7; $index++) {
            $decisions[] = new BacktestDecision(
                candle: $candle,
                entered: false,
                signal: StrategySignal::None,
                quantity: Option::none(),
                quantityUnit: 'units',
                stopLoss: Option::none(),
                takeProfit: Option::none(),
            );
        }

        return new SpecificPairBacktestResult(
            decisions: Vec::fromArray($decisions),
            orders: Vec::fromArray([]),
            initialCapital: $config->initialCapital,
            quantityUnit: 'units',
            unitsPerLot: 1.0,
            quantityMultiplier: 1.0,
            endingCapital: $config->initialCapital,
            executionConfiguration: new BacktestExecutionConfiguration(
                $config->slippage,
                $config->partialFill,
                $config->tradeCosts,
                $config->includeCashFlows,
            ),
            cashFlows: Vec::fromArray([]),
        );
    }
}
