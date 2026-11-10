<?php

declare(strict_types=1);

namespace Tests\Feature;

use App\Feature\Backtest\Model\MarketTypeBacktestPairRun;
use App\Feature\Backtest\Model\MarketTypeBacktestRun;
use App\Feature\MarketTypes\Model\MarketType;
use Illuminate\Foundation\Testing\RefreshDatabase;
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

        $this->delete('/workbench/tests/history')
            ->assertRedirect('/workbench/tests/history')
            ->assertSessionHas('status');

        $this->assertDatabaseCount('market_type_backtest_run', 0);
        $this->assertDatabaseCount('market_type_backtest_pair_run', 0);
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
            'result' => $status === 'succeeded' ? ['results' => [], 'order_history' => []] : null,
        ]);
    }
}
