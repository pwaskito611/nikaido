<?php

declare(strict_types=1);

namespace Tests\Feature;

use App\Feature\Backtest\Action\RunSpecificPairBacktestAction;
use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\MarketPairs\Model\MarketPair;
use App\Feature\MarketTypes\Model\MarketType;
use App\Feature\Timeframes\Model\TimeframeType;
use Illuminate\Foundation\Testing\RefreshDatabase;
use Mockery;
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
                    && $config->cpuProcessCount === 2
                    && ! $config->useFundamentals
                    && $config->useRelatedPairs
                    && $config->slippage->mode->value === 'dynamic'
                    && $config->partialFill->mode->value === 'volume',
            ))
            ->andReturn($this->nativeResponse());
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
            'cpu_process_count' => 2,
            'use_fundamentals' => false,
            'use_related_pairs' => true,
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
            ->assertJsonPath('schema_version', 1)
            ->assertJsonPath('status', 'completed')
            ->assertJsonCount(7, 'result.results')
            ->assertJsonPath('result.results.0.signal', 'none')
            ->assertJsonPath('result.execution_config.slippage_mode', 'dynamic')
            ->assertJsonPath('result.execution_config.slippage_direction', 'random')
            ->assertJsonPath('result.execution_config.partial_fill_mode', 'volume')
            ->assertJsonPath('result.execution_config.include_cash_flows', true)
            ->assertJsonPath('result.order_history', []);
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
            'cpu_process_count' => 65,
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
                'cpu_process_count',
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

    /**
     * @return array{schema_version: int, execution_key: string, status: string, result: array<string, mixed>}
     */
    private function nativeResponse(): array
    {
        return [
            'schema_version' => 1,
            'execution_key' => 'bt_test',
            'status' => 'completed',
            'result' => [
                'results' => array_fill(0, 7, ['signal' => 'none']),
                'order_history' => [],
                'execution_config' => [
                    'slippage_mode' => 'dynamic',
                    'slippage_direction' => 'random',
                    'partial_fill_mode' => 'volume',
                    'include_cash_flows' => true,
                ],
            ],
        ];
    }
}
