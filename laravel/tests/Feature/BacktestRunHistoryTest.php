<?php

declare(strict_types=1);

namespace Tests\Feature;

use App\Feature\Backtest\Model\MarketTypeBacktestPairRun;
use App\Feature\Backtest\Model\MarketTypeBacktestRun;
use App\Feature\MarketTypes\Model\MarketType;
use Illuminate\Foundation\Testing\RefreshDatabase;
use Illuminate\Support\Facades\DB;
use Tests\TestCase;

class BacktestRunHistoryTest extends TestCase
{
    use RefreshDatabase;

    public function test_history_lists_runs_and_links_to_their_details(): void
    {
        $run = $this->createRun('running');
        $this->createPairRun($run, 'pending');

        $this->get('/workbench/tests/history')
            ->assertOk()
            ->assertSee('Backtest history')
            ->assertSee('Forex')
            ->assertSee('2026-10-10 00:00:00')
            ->assertSee(route('workbench.tests.market-type-runs.show', $run));
    }

    public function test_delete_all_history_removes_runs_and_cascades_pair_results(): void
    {
        $run = $this->createRun('completed');
        $pairRun = $this->createPairRun($run, 'succeeded');
        DB::table('market_type_backtest_pair_summary')->insert([
            'pair_run_id' => $pairRun->id,
            'initial_capital' => 1000,
            'ending_capital' => 1000,
            'gross_realized_profit_loss' => 0,
            'realized_profit_loss' => 0,
            'total_trade_costs' => 0,
            'cash_flow_total' => 0,
            'timeframe' => '1h',
            'result_from' => '2026-10-10 00:00:00',
            'result_to' => '2026-10-11 00:00:00',
            'quantity_unit' => 'units',
            'units_per_lot' => 1,
            'quantity_multiplier' => 1,
        ]);
        DB::table('market_type_backtest_decision')->insert([
            'pair_run_id' => $pairRun->id,
            'decision_index' => 0,
            'candle_id' => 1,
            'pair_id' => 123,
            'timeframe_type_id' => 1,
            'candle_at' => '2026-10-10 01:00:00',
            'intrabar_phase' => 'open',
            'result' => false,
            'signal' => 'none',
            'quantity_unit' => 'units',
            'entry_order_status' => 'unknown',
            'open' => 1,
            'high' => 1,
            'low' => 1,
            'close' => 1,
            'mid_low' => 1,
            'midpoint' => 1,
            'mid_high' => 1,
            'source_high' => 1,
            'source_low' => 1,
            'volume_type' => 'traded',
        ]);
        DB::table('market_type_backtest_cash_flow')->insert([
            'pair_run_id' => $pairRun->id,
            'event_id' => 1,
            'order_key' => 1,
            'event_type' => 'dividend',
            'recognized_at' => '2026-10-10 01:00:00',
            'quantity' => 1,
            'amount_per_unit' => 1,
            'amount' => 1,
        ]);

        $this->delete('/workbench/tests/history')
            ->assertRedirect('/workbench/tests/history')
            ->assertSessionHas('status');

        $this->assertDatabaseCount('market_type_backtest_run', 0);
        $this->assertDatabaseCount('market_type_backtest_pair_run', 0);
        $this->assertDatabaseCount('market_type_backtest_pair_summary', 0);
        $this->assertDatabaseCount('market_type_backtest_decision', 0);
        $this->assertDatabaseCount('market_type_backtest_cash_flow', 0);
        $this->assertDatabaseMissing('market_type_backtest_pair_run', ['id' => $pairRun->id]);
    }

    private function createRun(string $status): MarketTypeBacktestRun
    {
        $marketType = MarketType::create(['name' => 'Forex']);

        return MarketTypeBacktestRun::query()->create([
            'market_type_id' => $marketType->id,
            'market_type_name' => $marketType->name,
            'configuration' => [
                'from' => '2026-10-10 00:00:00',
                'to' => '2026-10-11 00:00:00',
            ],
            'total_pairs' => 1,
            'status' => $status,
        ]);
    }

    private function createPairRun(
        MarketTypeBacktestRun $run,
        string $status,
    ): MarketTypeBacktestPairRun {
        return MarketTypeBacktestPairRun::query()->create([
            'run_id' => $run->id,
            'pair_id' => 123,
            'pair_name' => 'EUR/USD',
            'status' => $status,
        ]);
    }
}
