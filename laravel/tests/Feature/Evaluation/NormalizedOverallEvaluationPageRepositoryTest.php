<?php

declare(strict_types=1);

namespace Tests\Feature\Evaluation;

use App\Feature\Evaluation\Repository\NormalizedOverallEvaluationPageRepository;
use Illuminate\Foundation\Testing\RefreshDatabase;
use Illuminate\Support\Facades\DB;
use Illuminate\Support\Facades\Schema;
use Tests\TestCase;

class NormalizedOverallEvaluationPageRepositoryTest extends TestCase
{
    use RefreshDatabase;

    public function test_pair_runs_do_not_have_a_persisted_json_result_column(): void
    {
        $this->assertFalse(Schema::hasColumn('market_type_backtest_pair_run', 'result'));
    }

    public function test_it_pages_normalized_decisions_and_engine_rejections(): void
    {
        $runId = DB::table('market_type_backtest_run')->insertGetId([
            'market_type_id' => 1,
            'market_type_name' => 'Forex',
            'configuration' => json_encode([]),
            'total_pairs' => 1,
            'status' => 'completed',
            'created_at' => now(),
            'updated_at' => now(),
        ]);
        $pairRunId = DB::table('market_type_backtest_pair_run')->insertGetId([
            'run_id' => $runId,
            'pair_id' => 1,
            'pair_name' => 'EUR/USD',
            'status' => 'succeeded',
            'created_at' => now(),
            'updated_at' => now(),
        ]);
        DB::table('market_type_backtest_pair_summary')->insert([
            'pair_run_id' => $pairRunId,
            'initial_capital' => 1000,
            'ending_capital' => 1005,
            'gross_realized_profit_loss' => 6,
            'realized_profit_loss' => 5,
            'total_trade_costs' => 1,
            'cash_flow_total' => 0,
            'timeframe' => '1h',
            'result_from' => '2026-01-01 00:00:00',
            'result_to' => '2026-01-01 23:59:59',
            'quantity_unit' => 'units',
            'units_per_lot' => 1,
            'quantity_multiplier' => 1,
            'evaluated_candle_count' => 9,
            'created_at' => now(),
            'updated_at' => now(),
        ]);
        DB::table('market_type_backtest_decision')->insert([
            'pair_run_id' => $pairRunId,
            'decision_index' => 0,
            'candle_id' => 15,
            'pair_id' => 1,
            'timeframe_type_id' => 2,
            'candle_at' => '2026-01-01 01:00:00',
            'intrabar_phase' => 'open',
            'result' => false,
            'signal' => 'buy',
            'quantity' => 1,
            'quantity_unit' => 'units',
            'entry_order_status' => 'rejected',
            'entry_rejection_reason' => 'insufficient_margin',
            'open' => 1.1,
            'high' => 1.2,
            'low' => 1.0,
            'close' => 1.15,
            'mid_low' => 1.0,
            'midpoint' => 1.1,
            'mid_high' => 1.2,
            'source_high' => 1.2,
            'source_low' => 1.0,
            'volume_type' => 'traded',
            'created_at' => now(),
            'updated_at' => now(),
        ]);
        DB::table('market_type_backtest_decision')->insert([
            'pair_run_id' => $pairRunId,
            'decision_index' => 1,
            'candle_id' => 15,
            'pair_id' => 1,
            'timeframe_type_id' => 2,
            'candle_at' => '2026-01-01 01:00:00',
            'intrabar_phase' => 'high',
            'result' => false,
            'signal' => 'none',
            'quantity_unit' => 'units',
            'entry_order_status' => 'none',
            'open' => 1.1,
            'high' => 1.2,
            'low' => 1.0,
            'close' => 1.15,
            'mid_low' => 1.0,
            'midpoint' => 1.1,
            'mid_high' => 1.2,
            'source_high' => 1.2,
            'source_low' => 1.0,
            'volume_type' => 'traded',
            'created_at' => now(),
            'updated_at' => now(),
        ]);
        $orderHistoryId = DB::table('market_type_backtest_order_history')->insertGetId([
            'pair_run_id' => $pairRunId,
            'order_key' => 7,
            'signal' => 'buy',
            'open_date' => '2026-01-01 01:00:00',
            'close_date' => '2026-01-01 02:00:00',
            'entry_price' => 1.1,
            'entry_price_source' => 'ask',
            'strategy_quantity' => 1,
            'quantity_unit' => 'units',
            'quantity_multiplier' => 1,
            'pnl_multiplier' => 1,
            'risk_amount' => 10,
            'requested_risk_amount' => 10,
            'position_size' => 1,
            'requested_position_size' => 1,
            'remaining_entry_quantity' => 0,
            'remaining_position_size' => 0,
            'closed_position_size' => 1,
            'cancelled_entry_quantity' => 0,
            'cancelled_exit_quantity' => 0,
            'realized_profit_loss' => 5,
            'gross_realized_profit_loss' => 6,
            'capital_at_open' => 1000,
            'profit_loss' => 5,
            'capital_after_close' => 1005,
            'entry_spread' => 0.0002,
            'minimum_spread' => 0.0001,
            'maximum_spread' => 0.0004,
            'has_observed_spread' => true,
            'created_at' => now(),
            'updated_at' => now(),
        ]);
        $fillId = DB::table('market_type_backtest_order_fill')->insertGetId([
            'order_history_id' => $orderHistoryId,
            'side' => 'exit',
            'fill_index' => 0,
            'quantity' => 1,
            'price' => 1.15,
            'filled_at' => '2026-01-01 02:00:00',
            'source' => 'bid',
            'requested_quantity' => 1,
            'remaining_quantity' => 0,
            'fill_ratio' => 1,
            'status' => 'filled',
            'profit_loss' => 5,
            'capital_after' => 1005,
            'created_at' => now(),
            'updated_at' => now(),
        ]);
        DB::table('market_type_backtest_trade_cost')->insert([
            'order_history_id' => $orderHistoryId,
            'order_fill_id' => $fillId,
            'component' => 'commission',
            'amount' => 1,
            'created_at' => now(),
            'updated_at' => now(),
        ]);
        DB::table('market_type_backtest_order_observation')->insert([
            'order_history_id' => $orderHistoryId,
            'observation_type' => 'closest_to_stop_loss',
            'price' => 1.08,
            'observed_at' => '2026-01-01 01:30:00',
            'source' => 'bid',
            'distance' => 0.02,
            'created_at' => now(),
            'updated_at' => now(),
        ]);

        $repository = new NormalizedOverallEvaluationPageRepository;
        $orders = $repository->orders($runId, 1, 10);
        $decisions = $repository->decisions($runId, 1, 10);
        $rejections = $repository->rejectedOrders($runId, 1, 10);

        $this->assertSame(1, $orders['total']);
        $this->assertSame(7, $orders['data'][0]['id']);
        $this->assertSame(1.0, $orders['data'][0]['exit_fills'][0]['trade_costs']['commission']);
        $this->assertSame(0.02, $orders['data'][0]['closest_to_stop_loss']['distance']);
        $this->assertSame(0.0002, $orders['data'][0]['entry_spread']);
        $this->assertTrue($orders['data'][0]['has_observed_spread']);
        $this->assertSame(1, $decisions['total']);
        $this->assertSame('EUR/USD', $decisions['data'][0]['pair']);
        $this->assertSame(15, $decisions['data'][0]['candle']['id']);
        $this->assertSame(9, $repository->evaluatedCandleCount($runId));
        $this->assertSame(1, $repository->engineRejectedOrderCount($runId));
        $this->assertSame(0, $repository->sharedRejectedOrderCount($runId));
        $this->assertSame(1, $rejections['total']);
        $this->assertSame('engine', $rejections['data'][0]['source']);
        $this->assertSame('insufficient_margin', $rejections['data'][0]['reason']);
    }
}
