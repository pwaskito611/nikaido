<?php

declare(strict_types=1);

namespace Tests\Unit\Engine\Domain;

use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisInput;
use App\Feature\Evaluation\Process\SpreadStressTestProcess;
use Tests\TestCase;
use UnexpectedValueException;

class SpreadStressTestDomainTest extends TestCase
{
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
