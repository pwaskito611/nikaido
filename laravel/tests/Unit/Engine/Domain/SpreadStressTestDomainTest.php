<?php

declare(strict_types=1);

namespace Tests\Unit\Engine\Domain;

use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisInput;
use App\Feature\Evaluation\Process\SpreadStressTestProcess;
use App\Platform\Native\NativeEngine;
use Tests\TestCase;
use UnexpectedValueException;

class SpreadStressTestDomainTest extends TestCase
{
    public function test_persisted_spread_stress_maps_one_native_response_to_result_dtos(): void
    {
        $native = $this->createMock(NativeEngine::class);
        $native->expects($this->once())
            ->method('evaluate')
            ->with('persisted_spread_stress', [
                'result_json' => '{"result":{"pair":"EUR\\/USD","results":[],"order_history":[]}}',
                'addition_pips' => 1.0,
                'synthetic' => true,
                'output_capacity_limit' => 32 * 1024 * 1024,
            ])
            ->willReturn([
                'addition_pips' => 1.0,
                'synthetic' => true,
                'trades_with_observed_spread' => 0,
                'additional_entry_cost' => 0.00005,
                'additional_exit_cost' => 0.00005,
                'baseline_net_profit_loss' => 10.0,
                'scenario_net_profit_loss' => 9.9999,
                'stop_loss_touched_count' => 0,
                'stop_loss_triggered_by_spread_count' => 0,
                'trades' => [[
                    'order_id' => 4,
                    'pair' => 'EUR/USD',
                    'entry_spread_pips' => 0.0,
                    'minimum_spread_pips' => 0.0,
                    'maximum_spread_pips' => 0.0,
                    'scenario_minimum_spread_pips' => 1.0,
                    'scenario_maximum_spread_pips' => 1.0,
                    'additional_entry_cost' => 0.00005,
                    'additional_exit_cost' => 0.00005,
                    'stop_loss_touched' => false,
                    'stop_loss_triggered_by_spread' => false,
                    'baseline_profit_loss' => 10.0,
                    'scenario_profit_loss' => 9.9999,
                    'synthetic' => true,
                ]],
            ]);

        $result = (new SpreadStressTestProcess($native))
            ->executePersisted([
                'pair' => 'EUR/USD',
                'results' => [],
                'order_history' => [],
            ], 1.0, true)
            ->toArray();

        $this->assertSame(true, $result['synthetic']);
        $this->assertSame(0, $result['trades_with_observed_spread']);
        $this->assertSame(4, $result['trades'][0]['order_id']);
        $this->assertSame(9.9999, $result['trades'][0]['scenario_profit_loss']);
    }

    public function test_session_spread_stress_uses_the_rust_service_with_a_result_envelope(): void
    {
        $native = $this->createMock(NativeEngine::class);
        $native->expects($this->once())
            ->method('evaluate')
            ->with('persisted_spread_stress', [
                'result_json' => '{"result":{"pair":"EUR\\/USD","results":[],"order_history":[]}}',
                'addition_pips' => 1.0,
                'synthetic' => true,
                'output_capacity_limit' => 8 * 1024 * 1024,
            ])
            ->willReturn([
                'addition_pips' => 1.0,
                'synthetic' => true,
                'trades_with_observed_spread' => 0,
                'additional_entry_cost' => 0.0,
                'additional_exit_cost' => 0.0,
                'baseline_net_profit_loss' => 0.0,
                'scenario_net_profit_loss' => 0.0,
                'stop_loss_touched_count' => 0,
                'stop_loss_triggered_by_spread_count' => 0,
                'trades' => [],
            ]);

        $result = (new SpreadStressTestProcess($native))
            ->executeSessionResult([
                'pair' => 'EUR/USD',
                'results' => [],
                'order_history' => [],
            ], 1.0, true)
            ->toArray();

        $this->assertTrue($result['synthetic']);
        $this->assertSame(0, $result['trades_with_observed_spread']);
    }

    public function test_it_measures_entry_and_running_spreads_and_detects_a_spread_induced_stop(): void
    {
        $result = $this->runSpreadStress($this->backtest(), 1.0, false, 0.1);

        $trade = $result->trades->first();
        $this->assertEqualsWithDelta(2.0, $trade->entrySpreadPips, 0.000001);
        $this->assertEqualsWithDelta(2.0, $trade->minimumSpreadPips, 0.000001);
        $this->assertEqualsWithDelta(4.0, $trade->maximumSpreadPips, 0.000001);
        $this->assertSame(0.5, $trade->additionalEntryCost);
        $this->assertSame(0.5, $trade->additionalExitCost);
        $this->assertTrue($trade->stopLossTriggeredBySpread);
        $this->assertEqualsWithDelta(-12.0, $trade->scenarioProfitLoss, 0.000001);
        $this->assertEqualsWithDelta(1.0, $result->additionalEntryCost + $result->additionalExitCost, 0.000001);
        $this->assertSame(1, $result->stopLossTriggeredBySpreadCount);
    }

    public function test_it_uses_persisted_spread_summary_when_intrabar_decisions_are_absent(): void
    {
        $backtest = $this->backtest();
        $backtest['results'] = [];
        $backtest['order_history'][0]['entry_spread'] = 0.2;
        $backtest['order_history'][0]['minimum_spread'] = 0.2;
        $backtest['order_history'][0]['maximum_spread'] = 0.4;
        $backtest['order_history'][0]['has_observed_spread'] = true;

        $result = $this->runSpreadStress($backtest, 1.0, false, 0.1);

        $trade = $result->trades->first();
        $this->assertEqualsWithDelta(2.0, $trade->entrySpreadPips, 0.000001);
        $this->assertEqualsWithDelta(2.0, $trade->minimumSpreadPips, 0.000001);
        $this->assertEqualsWithDelta(4.0, $trade->maximumSpreadPips, 0.000001);
    }

    public function test_synthetic_spread_works_without_bid_ask_quotes(): void
    {
        $backtest = $this->backtest();
        foreach ($backtest['results'] as &$decision) {
            unset($decision['candle']['bid_open'], $decision['candle']['ask_open']);
        }
        unset($decision);

        $result = $this->runSpreadStress($backtest, 1.0, true, 0.1);

        $trade = $result->trades->first();
        $this->assertTrue($result->synthetic);
        $this->assertSame(0.0, $trade->entrySpreadPips);
        $this->assertSame(0.0, $trade->minimumSpreadPips);
        $this->assertSame(0.0, $trade->maximumSpreadPips);
        $this->assertSame(1.0, $result->additionalEntryCost + $result->additionalExitCost);
    }

    public function test_observed_mode_requires_bid_ask_data(): void
    {
        $backtest = $this->backtest();
        foreach ($backtest['results'] as &$decision) {
            unset($decision['candle']['bid_open'], $decision['candle']['ask_open']);
        }
        unset($decision);

        $this->expectException(UnexpectedValueException::class);
        $this->runSpreadStress($backtest, 1.0, false, 0.1);
    }

    public function test_open_position_spread_range_continues_after_a_partial_exit(): void
    {
        $backtest = $this->backtest();
        $backtest['results'][] = $this->decision('2026-10-10 11:00:00', 'close', 100.9, 101.5);
        $backtest['order_history'][0]['close_date'] = null;
        $backtest['order_history'][0]['close_price'] = null;
        $backtest['order_history'][0]['close_reason'] = null;
        $backtest['order_history'][0]['profit_loss'] = null;
        $backtest['order_history'][0]['realized_profit_loss'] = 2.0;
        $backtest['order_history'][0]['position_size'] = 10.0;
        $backtest['order_history'][0]['closed_position_size'] = 4.0;
        $backtest['order_history'][0]['remaining_position_size'] = 6.0;
        $backtest['order_history'][0]['exit_fills'] = [[
            'quantity' => 4.0,
            'price' => 100.3,
            'date' => '2026-10-10 10:00:00',
            'source' => 'bid_close',
        ]];

        $result = $this->runSpreadStress($backtest, 0.0, false, 0.1);

        $this->assertEqualsWithDelta(6.0, $result->trades->first()->maximumSpreadPips, 0.000001);
    }

    private function runSpreadStress(array $backtest, float $additionPips, bool $synthetic, float $pipSize)
    {
        $input = BacktestAnalysisInput::fromPersistedResult($backtest);

        return (new SpreadStressTestProcess)->execute($input, $additionPips, $synthetic, $pipSize);
    }

    /** @return array<string, mixed> */
    private function backtest(): array
    {
        return [
            'pair' => 'EUR/JPY',
            'initial_capital' => 10000.0,
            'results' => [
                $this->decision('2026-10-10 09:00:00', 'open', 100.0, 100.2),
                $this->decision('2026-10-10 10:00:00', 'low', 99.02, 99.42),
                $this->decision('2026-10-10 10:00:00', 'close', 100.5, 100.8),
            ],
            'order_history' => [[
                'id' => 1,
                'pair' => 'EUR/JPY',
                'signal' => 'long',
                'open_date' => '2026-10-10 09:00:00',
                'close_date' => '2026-10-10 10:00:00',
                'entry_price' => 100.1,
                'entry_price_source' => 'ask_open',
                'stop_loss' => 99.0,
                'take_profit' => 102.3,
                'close_price' => 100.6,
                'close_reason' => 'close',
                'position_size' => 10.0,
                'closed_position_size' => 10.0,
                'remaining_position_size' => 0.0,
                'pnl_multiplier' => 1.0,
                'profit_loss' => 5.0,
                'realized_profit_loss' => 5.0,
                'gross_realized_profit_loss' => 5.0,
                'trade_costs' => [],
                'entry_fills' => [[
                    'quantity' => 10.0,
                    'price' => 100.1,
                    'date' => '2026-10-10 09:00:00',
                    'source' => 'ask_open',
                ]],
                'exit_fills' => [[
                    'quantity' => 10.0,
                    'price' => 100.6,
                    'date' => '2026-10-10 10:00:00',
                    'source' => 'close',
                ]],
                'adverse_extreme' => [
                    'price' => 99.02,
                    'date' => '2026-10-10 10:00:00',
                    'source' => 'bid_low',
                ],
            ]],
        ];
    }

    /** @return array<string, mixed> */
    private function decision(string $date, string $phase, float $bid, float $ask): array
    {
        return [
            'pair' => 'EUR/JPY',
            'signal' => 'none',
            'candle' => [
                'price_date' => $date,
                'intrabar_phase' => $phase,
                'bid_open' => $bid,
                'ask_open' => $ask,
            ],
        ];
    }
}
