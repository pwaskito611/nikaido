<?php

declare(strict_types=1);

namespace Tests\Feature;

use App\Feature\Backtest\Action\InitiateMarketTypeBacktestAction;
use App\Feature\Backtest\Action\MarketTypeBacktests\CombineMarketTypeBacktestResultsAction;
use App\Feature\Backtest\Action\MarketTypeBacktests\RecordMarketTypeBacktestPairResultAction;
use App\Feature\Backtest\Action\RunConfiguredPairBacktestAction;
use App\Feature\Backtest\Config\ConfiguredPairBacktestInput;
use App\Feature\Backtest\Job\RunMarketTypeBacktestPairJob;
use App\Feature\Backtest\Model\MarketTypeBacktestPairRun;
use App\Feature\Backtest\Model\MarketTypeBacktestRun;
use App\Feature\Backtest\Repository\MarketTypeBacktestRunRepository;
use App\Feature\Evaluation\Repository\NormalizedOverallEvaluationPageRepository;
use App\Feature\MarketPairs\Model\MarketPair;
use App\Feature\MarketPairs\Repository\MarketPairRepository;
use App\Feature\MarketPrice\Model\MarketPrice;
use App\Feature\MarketTypes\Model\MarketType;
use App\Feature\MarketTypes\Repository\MarketTypeRepository;
use App\Feature\Timeframes\Model\TimeframeType;
use App\Feature\Timeframes\Repository\TimeframeTypeRepository;
use App\Platform\Native\NativeEngine;
use Exact\Collection\Vec;
use Illuminate\Contracts\Bus\Dispatcher;
use Illuminate\Foundation\Testing\RefreshDatabase;
use Illuminate\Support\Facades\Bus;
use Illuminate\Support\Facades\Log;
use Mockery;
use RuntimeException;
use Tests\TestCase;

class MarketTypeBacktestTest extends TestCase
{
    use RefreshDatabase;

    protected function setUp(): void
    {
        parent::setUp();
        config(['queue.default' => 'database']);
    }

    public function test_market_type_endpoint_queues_jobs_only_for_pairs_with_matching_prices(): void
    {
        Bus::fake();
        $type = MarketType::create(['name' => 'Forex']);
        $timeframe = TimeframeType::create(['name' => '1h']);
        $otherTimeframe = TimeframeType::create(['name' => '4h']);
        $eligibleOne = $this->createPairWithPrice($type, 'EUR', 'USD', $timeframe, '2026-10-10 10:00:00');
        $eligibleTwo = $this->createPairWithPrice($type, 'GBP', 'USD', $timeframe, '2026-10-10 11:00:00');
        $excludedPair = $this->createPairWithPrice($type, 'EUR', 'GBP', $timeframe, '2026-10-10 12:00:00');
        $this->createPairWithPrice($type, 'AUD', 'USD', $otherTimeframe, '2026-10-10 10:00:00');
        $this->createPairWithPrice($type, 'NZD', 'USD', $timeframe, '2026-10-12 10:00:00');
        $otherType = MarketType::create(['name' => 'Crypto']);
        $this->createPairWithPrice($otherType, 'BTC', 'USD', $timeframe, '2026-10-10 10:00:00');

        $this->get('/workbench/tests/create')
            ->assertOk()
            ->assertSee('Single pair')
            ->assertSee('Multi pair')
            ->assertSee('Exclude pairs')
            ->assertSee('Include CFD dividend adjustments')
            ->assertSee('Shared portfolio capital')
            ->assertSee('Separate capital per pair')
            ->assertSee('CPU workers per pair')
            ->assertSee('Use fundamental data as strategy context')
            ->assertSee('Use related-pair candles as strategy context')
            ->assertDontSee('id="use_fundamentals" name="use_fundamentals" value="1" checked', false)
            ->assertDontSee('id="use_related_pairs" name="use_related_pairs" value="1" checked', false)
            ->assertSee('EUR/GBP');

        $this->post('/workbench/tests', $this->requestPayload([
            'test_type' => 'market_type',
            'market_type_id' => $type->id,
            'timeframe_type_id' => $timeframe->id,
            'excluded_pair_ids' => [$excludedPair->id],
            'slippage_enabled' => '1',
            'slippage_pips' => '1.5',
            'slippage_pip_size' => '0.01',
            'partial_fill_enabled' => '1',
            'partial_fill_ratio' => '0.25',
            'unfilled_order_policy' => 'cancel',
            'include_cash_flows' => '1',
            'cpu_process_count' => '2',
            'use_fundamentals' => '0',
            'use_related_pairs' => '1',
        ]))->assertRedirect('/workbench/tests/market-type-runs/1');

        $run = MarketTypeBacktestRun::query()->findOrFail(1);
        $this->assertSame('running', $run->status);
        $this->assertSame(2, $run->total_pairs);
        $this->assertSame(2, $run->pairRuns()->where('status', 'pending')->count());
        $this->assertFalse($run->pairRuns()->where('pair_id', $excludedPair->id)->exists());
        $this->assertArrayNotHasKey('test_type', $run->configuration);
        $this->assertArrayNotHasKey('excluded_pair_ids', $run->configuration);
        $this->assertSame('1h', $run->configuration['timeframe_name']);
        $this->assertSame('shared', $run->configuration['capital_mode']);
        $this->assertTrue(filter_var($run->configuration['slippage_enabled'], FILTER_VALIDATE_BOOLEAN));
        $this->assertSame('1.5', $run->configuration['slippage_pips']);
        $this->assertSame('0.01', $run->configuration['slippage_pip_size']);
        $this->assertTrue(filter_var($run->configuration['partial_fill_enabled'], FILTER_VALIDATE_BOOLEAN));
        $this->assertSame('0.25', $run->configuration['partial_fill_ratio']);
        $this->assertSame('cancel', $run->configuration['unfilled_order_policy']);
        $this->assertTrue(filter_var($run->configuration['include_cash_flows'], FILTER_VALIDATE_BOOLEAN));
        $this->assertSame(2, (int) $run->configuration['cpu_process_count']);
        $this->assertFalse(filter_var($run->configuration['use_fundamentals'], FILTER_VALIDATE_BOOLEAN));
        $this->assertTrue(filter_var($run->configuration['use_related_pairs'], FILTER_VALIDATE_BOOLEAN));
        Bus::assertDispatched(RunMarketTypeBacktestPairJob::class, 2);

        foreach ([$eligibleOne, $eligibleTwo] as $pair) {
            $pairRun = $run->pairRuns()->where('pair_id', $pair->id)->firstOrFail();
            Bus::assertDispatched(
                RunMarketTypeBacktestPairJob::class,
                static fn (RunMarketTypeBacktestPairJob $job): bool => $job->pairRunId === $pairRun->id,
            );
        }

        $this->get("/workbench/tests/market-type-runs/{$run->id}")
            ->assertOk()
            ->assertSee('Forex')
            ->assertSee('1h')
            ->assertSee('EUR/USD')
            ->assertSee('PENDING')
            ->assertSee('A queue worker must be running to process this backtest')
            ->assertSee('php artisan queue:work --tries=1 --timeout=0');
    }

    public function test_all_categories_backtest_queues_eligible_pairs_across_categories(): void
    {
        Bus::fake();
        $forex = MarketType::create(['name' => 'Forex']);
        $commodity = MarketType::create(['name' => 'Commodity']);
        $index = MarketType::create(['name' => 'Index']);
        $timeframe = TimeframeType::create(['name' => '1h']);
        $forexPair = $this->createPairWithPrice($forex, 'EUR', 'USD', $timeframe, '2026-10-10 10:00:00');
        $commodityPair = $this->createPairWithPrice($commodity, 'XAU', 'USD', $timeframe, '2026-10-10 10:00:00');
        $excludedPair = $this->createPairWithPrice($index, 'US', '500', $timeframe, '2026-10-10 10:00:00');

        $this->get('/workbench/tests/create')
            ->assertOk()
            ->assertSee('All categories');

        $this->post('/workbench/tests', $this->requestPayload([
            'market_type_id' => 'all',
            'timeframe_type_id' => $timeframe->id,
            'excluded_pair_ids' => [$excludedPair->id],
        ]))->assertRedirect('/workbench/tests/market-type-runs/1');

        $run = MarketTypeBacktestRun::query()->findOrFail(1);
        $this->assertNull($run->market_type_id);
        $this->assertSame('All Categories', $run->market_type_name);
        $this->assertSame(2, $run->total_pairs);
        $this->assertEqualsCanonicalizing(
            [$forexPair->id, $commodityPair->id],
            $run->pairRuns()->pluck('pair_id')->all(),
        );
        $this->assertFalse($run->pairRuns()->where('pair_id', $excludedPair->id)->exists());
        Bus::assertDispatched(RunMarketTypeBacktestPairJob::class, 2);
    }

    public function test_specific_pair_workbench_run_is_persisted_and_queued_as_one_pair_run(): void
    {
        Bus::fake();
        $type = MarketType::create(['name' => 'Forex']);
        $timeframe = TimeframeType::create(['name' => '1h']);
        $pair = $this->createPairWithPrice($type, 'EUR', 'USD', $timeframe, '2026-10-10 10:00:00');

        $this->post('/workbench/tests', $this->requestPayload([
            'test_type' => 'specific_pair',
            'market_pair_id' => $pair->id,
            'timeframe_type_id' => $timeframe->id,
        ]))->assertRedirect('/workbench/tests/market-type-runs/1');

        $run = MarketTypeBacktestRun::query()->findOrFail(1);
        $pairRun = $run->pairRuns()->firstOrFail();

        $this->assertNull($run->market_type_id);
        $this->assertSame('Single Pair · EUR/USD', $run->market_type_name);
        $this->assertSame(1, $run->total_pairs);
        $this->assertSame('separate', $run->configuration['capital_mode']);
        $this->assertSame($pair->id, $pairRun->pair_id);
        $this->assertSame('EUR/USD', $pairRun->pair_name);
        $this->assertSame('pending', $pairRun->status);
        Bus::assertDispatched(RunMarketTypeBacktestPairJob::class, 1);
    }

    public function test_invalid_market_type_is_rejected_and_empty_eligible_set_completes_immediately(): void
    {
        Bus::fake();
        $type = MarketType::create(['name' => 'Forex']);
        $timeframe = TimeframeType::create(['name' => '1h']);

        $this->from('/workbench/tests/create')
            ->post('/workbench/tests', $this->requestPayload([
                'test_type' => 'market_type',
                'market_type_id' => 999,
                'timeframe_type_id' => $timeframe->id,
            ]))
            ->assertRedirect('/workbench/tests/create')
            ->assertSessionHasErrors('market_type_id');
        $this->assertDatabaseCount('market_type_backtest_run', 0);

        $this->from('/workbench/tests/create')
            ->post('/workbench/tests', $this->requestPayload([
                'market_type_id' => $type->id,
                'timeframe_type_id' => $timeframe->id,
                'capital_mode' => 'invalid',
            ]))
            ->assertRedirect('/workbench/tests/create')
            ->assertSessionHasErrors('capital_mode');
        $this->assertDatabaseCount('market_type_backtest_run', 0);

        $this->post('/workbench/tests', $this->requestPayload([
            'test_type' => 'market_type',
            'market_type_id' => $type->id,
            'timeframe_type_id' => $timeframe->id,
            'capital_mode' => 'separate',
        ]))->assertRedirect('/workbench/tests/market-type-runs/1');

        $run = MarketTypeBacktestRun::query()->findOrFail(1);
        $this->assertSame('separate', $run->configuration['capital_mode']);
        $this->assertSame(0, $run->total_pairs);
        $this->assertSame('completed', $run->status);
        $this->assertFalse(filter_var($run->configuration['include_cash_flows'], FILTER_VALIDATE_BOOLEAN));
        $this->assertNotNull($run->completed_at);
        Bus::assertNotDispatched(RunMarketTypeBacktestPairJob::class);
    }

    public function test_parallel_test_rejects_excluding_a_pair_from_another_market_type(): void
    {
        Bus::fake();
        $type = MarketType::create(['name' => 'Forex']);
        $otherType = MarketType::create(['name' => 'Crypto']);
        $timeframe = TimeframeType::create(['name' => '1h']);
        $foreignPair = $this->createPairWithPrice($otherType, 'BTC', 'USD', $timeframe, '2026-10-10 10:00:00');
        $this->createPairWithPrice($type, 'EUR', 'USD', $timeframe, '2026-10-10 10:00:00');

        $this->from('/workbench/tests/create')
            ->post('/workbench/tests', $this->requestPayload([
                'market_type_id' => $type->id,
                'timeframe_type_id' => $timeframe->id,
                'excluded_pair_ids' => [$foreignPair->id],
            ]))
            ->assertRedirect('/workbench/tests/create')
            ->assertSessionHasErrors('excluded_pair_ids.0');

        $this->assertDatabaseCount('market_type_backtest_run', 0);
        Bus::assertNotDispatched(RunMarketTypeBacktestPairJob::class);
    }

    public function test_parallel_test_rejects_sync_queue_driver_instead_of_running_inline(): void
    {
        Bus::fake();
        config(['queue.default' => 'sync']);
        $type = MarketType::create(['name' => 'Forex']);
        $timeframe = TimeframeType::create(['name' => '1h']);
        $this->createPairWithPrice($type, 'EUR', 'USD', $timeframe, '2026-10-10 10:00:00');

        $this->from('/workbench/tests/create')
            ->post('/workbench/tests', $this->requestPayload([
                'test_type' => 'market_type',
                'market_type_id' => $type->id,
                'timeframe_type_id' => $timeframe->id,
            ]))
            ->assertRedirect('/workbench/tests/create')
            ->assertSessionHasErrors('test_type');

        $this->assertDatabaseCount('market_type_backtest_run', 0);
        Bus::assertNotDispatched(RunMarketTypeBacktestPairJob::class);
    }

    public function test_pair_job_reuses_specific_pair_action_and_duplicate_delivery_does_not_rewrite_status(): void
    {
        $pair = $this->createPairWithPrice(
            MarketType::create(['name' => 'Forex']),
            'EUR',
            'USD',
            TimeframeType::create(['name' => '1h']),
            '2026-10-10 10:00:00',
        );
        $run = $this->createRun($pair);
        $pairRun = $run->pairRuns()->firstOrFail();
        $specificBacktest = Mockery::mock(RunConfiguredPairBacktestAction::class);
        $specificBacktest->shouldReceive('persist')
            ->once()
            ->with(Mockery::on(static fn (ConfiguredPairBacktestInput $input): bool => $input->marketPairId === $pair->id
                && $input->timeframeTypeId === 1), $pairRun->id)
            ->andReturnUsing(function () use ($pairRun, $run): void {
                $pairRun->update([
                    'status' => 'succeeded',
                    'completed_at' => now(),
                ]);
                $run->update([
                    'status' => 'completed',
                    'completed_at' => now(),
                ]);
            });

        $job = new RunMarketTypeBacktestPairJob($pairRun->id);
        $runs = app(MarketTypeBacktestRunRepository::class);
        $job->handle($specificBacktest, $runs);
        $job->handle($specificBacktest, $runs);

        $pairRun->refresh();
        $this->assertSame('succeeded', $pairRun->status);
        $this->assertSame('completed', $run->fresh()->status);
    }

    public function test_successful_pair_result_opens_a_saved_analysis_page_from_the_run_table(): void
    {
        $pair = $this->createPairWithPrice(
            MarketType::create(['name' => 'Forex']),
            'EUR',
            'USD',
            TimeframeType::create(['name' => '1h']),
            '2026-10-10 10:00:00',
        );
        $run = $this->createRun($pair);
        $pairRun = $run->pairRuns()->firstOrFail();
        $pairResult = [
            'pair' => 'EUR/USD',
            'timeframe' => '1h',
            'from' => '2026-10-10 00:00:00',
            'to' => '2026-10-11 00:00:00',
            'initial_capital' => 10000.0,
            'ending_capital' => 10000.0,
            'results' => [[
                'candle' => ['price_date' => '2026-10-10 10:00:00', 'close' => '1.100000'],
                'result' => false,
                'signal' => 'none',
                'quantity' => null,
                'quantity_unit' => 'units',
                'stop_loss' => null,
                'take_profit' => null,
            ]],
            'order_history' => [],
        ];
        $pairRun->update([
            'status' => 'succeeded',
            'completed_at' => now(),
        ]);

        $this->get("/workbench/tests/market-type-runs/{$run->id}")
            ->assertOk()
            ->assertSee('Detail ↗')
            ->assertSee('target="_blank"', false)
            ->assertDontSee('View saved result');

        $native = Mockery::mock(NativeEngine::class);
        $native->shouldReceive('evaluate')
            ->once()
            ->with('evaluation_page', [
                'run_id' => $run->id,
                'pair_run_id' => $pairRun->id,
                'page' => 1,
                'page_size' => 10,
                'cluster_count' => 0,
                'selected_cluster' => 1,
                'configuration_json' => '{}',
                'market_type_name' => '',
            ])
            ->andReturn([
                ...$this->persistedEvaluationPage(
                    $pairResult,
                    1,
                    [
                        'profitFactor' => null,
                        'closedTradeCount' => 0,
                        'averageDrawdownPercent' => 0.0,
                        'maximumDrawdownPercent' => 0.0,
                        'medianDrawdownPercent' => 0.0,
                    ],
                ),
            ]);
        $this->app->instance(NativeEngine::class, $native);

        $this->get("/workbench/tests/market-type-runs/{$run->id}/pairs/{$pairRun->id}")
            ->assertOk()
            ->assertSee('EUR/USD')
            ->assertSee('Capital movement')
            ->assertSee('Order history')
            ->assertSee('Intrabar decisions')
            ->assertSee('CLUSTER ANALYSIS')
            ->assertSee('Fluctuation Stress Test')
            ->assertSee('Monte Carlo Simulation')
            ->assertSee('2026-10-10 10:00:00');
    }

    public function test_overall_result_combines_successful_pairs_and_uses_shared_analysis_controls(): void
    {
        $type = MarketType::create(['name' => 'Forex']);
        $timeframe = TimeframeType::create(['name' => '1h']);
        $pairOne = $this->createPairWithPrice($type, 'EUR', 'USD', $timeframe, '2026-10-10 10:00:00');
        $pairTwo = $this->createPairWithPrice($type, 'GBP', 'USD', $timeframe, '2026-10-10 11:00:00');
        $run = $this->createRun($pairOne, $pairTwo);
        $run->update(['status' => 'completed_with_failures']);
        $run->update(['configuration' => [...$run->configuration, 'capital_mode' => 'separate']]);

        $successfulRun = $run->pairRuns()->where('pair_id', $pairOne->id)->firstOrFail();
        $successfulPairResult = [
            'pair' => 'EUR/USD',
            'timeframe' => '1h',
            'from' => '2026-10-10 00:00:00',
            'to' => '2026-10-11 00:00:00',
            'initial_capital' => 10000.0,
            'ending_capital' => 10100.0,
            'results' => [[
                'candle' => ['price_date' => '2026-10-10 10:00:00', 'close' => '1.100000'],
                'result' => false,
                'signal' => 'none',
                'quantity' => null,
                'quantity_unit' => 'units',
                'stop_loss' => null,
                'take_profit' => null,
            ]],
            'order_history' => [[
                'id' => 1,
                'signal' => 'long',
                'open_date' => '2026-10-10 10:00:00',
                'close_date' => '2026-10-10 10:30:00',
                'entry_price' => 1.1,
                'entry_price_source' => 'ask_open',
                'stop_loss' => 1.09,
                'take_profit' => 1.12,
                'close_reason' => 'take_profit',
                'close_price' => 1.12,
                'strategy_quantity' => 10000.0,
                'quantity_unit' => 'units',
                'quantity_multiplier' => 1.0,
                'pnl_multiplier' => 1.0,
                'closest_to_stop_loss' => null,
                'closest_to_take_profit' => null,
                'adverse_extreme' => null,
                'favorable_extreme' => null,
                'risk_amount' => 100.0,
                'requested_risk_amount' => 100.0,
                'position_size' => 10000.0,
                'requested_position_size' => 10000.0,
                'remaining_entry_quantity' => 0.0,
                'remaining_position_size' => 0.0,
                'closed_position_size' => 10000.0,
                'cancelled_entry_quantity' => 0.0,
                'cancelled_exit_quantity' => 0.0,
                'entry_fills' => [],
                'exit_fills' => [],
                'realized_profit_loss' => 100.0,
                'capital_at_open' => 10000.0,
                'profit_loss' => 100.0,
                'capital_after_close' => 10100.0,
            ]],
        ];
        $successfulRun->update([
            'status' => 'succeeded',
            'completed_at' => now(),
        ]);

        $failedRun = $run->pairRuns()->where('pair_id', $pairTwo->id)->firstOrFail();
        $failedPairResult = [
            'initial_capital' => 8000.0,
            'ending_capital' => 9000.0,
            'results' => [],
            'order_history' => [],
        ];
        $failedRun->update([
            'status' => 'succeeded',
            'completed_at' => now(),
        ]);
        $pairResults = [
            $successfulRun->id => $successfulPairResult,
            $failedRun->id => $failedPairResult,
        ];

        $this->get("/workbench/tests/market-type-runs/{$run->id}")
            ->assertOk()
            ->assertSee('Overall result ↗');

        $native = Mockery::mock(NativeEngine::class);
        $native->shouldReceive('evaluate')
            ->times(3)
            ->with('persisted_overall_evaluation', Mockery::type('array'))
            ->andReturnUsing(function (string $operation, array $input) use ($run, $pairResults): array {
                $configuration = json_decode($input['configuration_json'], true, 512, JSON_THROW_ON_ERROR);
                $pairRuns = $run->pairRuns()
                    ->where('status', 'succeeded')
                    ->orderBy('id')
                    ->get()
                    ->map(static function (MarketTypeBacktestPairRun $pairRun) use ($pairResults): MarketTypeBacktestPairRun {
                        $pairResult = new MarketTypeBacktestPairRun;
                        $pairResult->setAttribute('pair_name', $pairRun->pair_name);
                        $pairResult->setAttribute('result', $pairResults[$pairRun->id]);

                        return $pairResult;
                    });
                $run->configuration = $configuration;
                $run->market_type_name = $input['market_type_name'];
                $result = app(CombineMarketTypeBacktestResultsAction::class)
                    ->execute($run, Vec::fromArray($pairRuns->all()));

                return ['result' => $result, 'successful_pair_count' => $pairRuns->count()];
            });
        $native->shouldReceive('evaluate')
            ->times(3)
            ->with('session_evaluation_page', Mockery::type('array'))
            ->andReturnUsing(function (string $operation, array $input): array {
                return $this->persistedEvaluationPage(
                    json_decode($input['result_json'], true, 512, JSON_THROW_ON_ERROR),
                    2,
                    [
                        'profitFactor' => null,
                        'closedTradeCount' => 1,
                        'averageDrawdownPercent' => 0.0,
                        'maximumDrawdownPercent' => 0.0,
                        'medianDrawdownPercent' => 0.0,
                    ],
                );
            });
        $normalizedPage = Mockery::mock(NormalizedOverallEvaluationPageRepository::class);
        $normalizedOrder = $successfulPairResult['order_history'][0] + ['pair' => 'EUR/USD'];
        $normalizedDecision = $successfulPairResult['results'][0] + ['pair' => 'EUR/USD'];
        $normalizedPage->shouldReceive('orders')->times(3)->with($run->id, 1, 10)->andReturn([
            'data' => [$normalizedOrder],
            'total' => 1,
            'per_page' => 10,
            'current_page' => 1,
        ]);
        $normalizedPage->shouldReceive('decisions')->times(3)->with($run->id, 1, 10)->andReturn([
            'data' => [$normalizedDecision],
            'total' => 1,
            'per_page' => 10,
            'current_page' => 1,
        ]);
        $normalizedPage->shouldReceive('rejectedOrders')->times(3)->with($run->id, 1, 10)->andReturn([
            'data' => [],
            'total' => 0,
            'per_page' => 10,
            'current_page' => 1,
        ]);
        $normalizedPage->shouldReceive('evaluatedCandleCount')->times(3)->with($run->id)->andReturn(1);
        $normalizedPage->shouldReceive('engineRejectedOrderCount')->times(3)->with($run->id)->andReturn(0);
        $normalizedPage->shouldReceive('sharedRejectedOrderCount')->times(3)->with($run->id)->andReturn(0);
        $native->shouldReceive('evaluate')
            ->once()
            ->with('persisted_stress', Mockery::on(
                static function (array $input): bool {
                    return ($input['stress_parameter'] ?? null) === 0.5
                        && is_string($input['result_json'] ?? null);
                },
            ))
            ->andReturn([
                'baseline' => ['hasProfitFactor' => false, 'values' => array_fill(0, 25, 0.0)],
                'scenario' => ['hasProfitFactor' => false, 'values' => array_fill(0, 25, 0.0)],
            ]);
        $this->app->instance(NativeEngine::class, $native);
        $this->app->instance(NormalizedOverallEvaluationPageRepository::class, $normalizedPage);

        $this->get("/workbench/tests/market-type-runs/{$run->id}/overall")
            ->assertOk()
            ->assertSee('Overall backtest results')
            ->assertSee('2 successful pair(s)')
            ->assertSee('Separate capital per pair')
            ->assertSee('Overall initial and ending capital are sums')
            ->assertSee('AVERAGE INITIAL CAPITAL / PAIR')
            ->assertSee('AVERAGE ENDING CAPITAL / PAIR')
            ->assertSee('9,000.00')
            ->assertSee('9,550.00')
            ->assertSee('EUR/USD')
            ->assertSee('CLUSTER ANALYSIS')
            ->assertSee('Fluctuation Stress Test')
            ->assertSee('Monte Carlo Simulation')
            ->assertSee('100.00')
            ->assertSee('1.100000');

        $run->update(['configuration' => [...$run->configuration, 'capital_mode' => 'shared']]);
        $this->get("/workbench/tests/market-type-runs/{$run->id}/overall")
            ->assertOk()
            ->assertSee('Shared portfolio capital')
            ->assertSee('synchronizes entries and exits chronologically')
            ->assertSee('same account unit')
            ->assertDontSee('AVERAGE INITIAL CAPITAL / PAIR');

        $this->get("/workbench/tests/market-type-runs/{$run->id}/overall?stress_x=0.5")
            ->assertOk()
            ->assertSee('STRESS SCENARIO')
            ->assertSee('100.00');

    }

    public function test_parent_completes_after_all_pair_jobs_and_retains_success_when_another_pair_fails(): void
    {
        $type = MarketType::create(['name' => 'Forex']);
        $timeframe = TimeframeType::create(['name' => '1h']);
        $pairOne = $this->createPairWithPrice($type, 'EUR', 'USD', $timeframe, '2026-10-10 10:00:00');
        $pairTwo = $this->createPairWithPrice($type, 'GBP', 'USD', $timeframe, '2026-10-10 10:00:00');
        $run = $this->createRun($pairOne, $pairTwo);
        $pairRuns = $run->pairRuns()->orderBy('id')->get();

        $specificBacktest = Mockery::mock(RunConfiguredPairBacktestAction::class);
        $specificBacktest->shouldReceive('persist')
            ->once()
            ->with(Mockery::type(ConfiguredPairBacktestInput::class), $pairRuns[0]->id)
            ->andReturnUsing(function () use ($pairRuns): void {
                $pairRuns[0]->update([
                    'status' => 'succeeded',
                    'completed_at' => now(),
                ]);
            });
        (new RunMarketTypeBacktestPairJob($pairRuns[0]->id))->handle(
            $specificBacktest,
            app(MarketTypeBacktestRunRepository::class),
        );

        $this->assertSame('running', $run->fresh()->status);
        $this->assertNull($run->fresh()->completed_at);

        Log::spy();
        $exception = new RuntimeException('pair calculation failed');
        (new RunMarketTypeBacktestPairJob($pairRuns[1]->id))->failed($exception);
        Log::shouldHaveReceived('error')->once()->with(
            'Market-type pair backtest job failed permanently.',
            Mockery::on(static fn (array $context): bool => $context['pair_run_id'] === $pairRuns[1]->id
                && $context['exception_class'] === RuntimeException::class
                && $context['exception_message'] === 'pair calculation failed'),
        );

        $this->assertSame('completed_with_failures', $run->fresh()->status);
        $this->assertSame(1, $run->pairRuns()->where('status', 'succeeded')->count());
        $this->assertSame(1, $run->pairRuns()->where('status', 'failed')->count());
        $this->assertSame(
            'Backtest failed. Check application logs for details.',
            $run->pairRuns()->where('status', 'failed')->value('failure_message'),
        );
    }

    public function test_pair_job_logs_pair_and_category_context_on_backtest_exception(): void
    {
        $type = MarketType::create(['name' => 'Forex']);
        $timeframe = TimeframeType::create(['name' => '1h']);
        $pair = $this->createPairWithPrice($type, 'GBP', 'USD', $timeframe, '2026-10-10 10:00:00');
        $run = $this->createRun($pair);
        $pairRun = $run->pairRuns()->firstOrFail();
        $exception = new RuntimeException('pair calculation failed');
        $specificBacktest = Mockery::mock(RunConfiguredPairBacktestAction::class);
        $specificBacktest->shouldReceive('persist')
            ->once()
            ->with(Mockery::type(ConfiguredPairBacktestInput::class), $pairRun->id)
            ->andThrow($exception);

        Log::spy();
        try {
            (new RunMarketTypeBacktestPairJob($pairRun->id))->handle(
                $specificBacktest,
                app(MarketTypeBacktestRunRepository::class),
            );
            $this->fail('The pair backtest exception should be rethrown for queue retry handling.');
        } catch (RuntimeException $caught) {
            $this->assertSame($exception, $caught);
        }

        Log::shouldHaveReceived('error')->once()->with(
            'Market-type pair backtest attempt failed.',
            Mockery::on(static fn (array $context): bool => $context['market_type_backtest_run_id'] === $run->id
                && $context['market_type_id'] === $type->id
                && $context['market_type_name'] === 'Forex'
                && $context['pair_run_id'] === $pairRun->id
                && $context['pair_id'] === $pair->id
                && $context['pair_name'] === 'GBP/USD'
                && $context['attempt'] === 1
                && $context['exception_class'] === RuntimeException::class
                && $context['exception_message'] === 'pair calculation failed'),
        );
    }

    public function test_dispatch_failure_marks_only_that_pair_failed_and_finishes_run(): void
    {
        $pair = $this->createPairWithPrice(
            MarketType::create(['name' => 'Forex']),
            'EUR',
            'USD',
            TimeframeType::create(['name' => '1h']),
            '2026-10-10 10:00:00',
        );
        $dispatcher = Mockery::mock(Dispatcher::class);
        $dispatcher->shouldReceive('dispatch')
            ->once()
            ->with(Mockery::type(RunMarketTypeBacktestPairJob::class))
            ->andThrow(new RuntimeException('queue unavailable'));
        $action = new InitiateMarketTypeBacktestAction(
            $dispatcher,
            app(MarketPairRepository::class),
            app(MarketTypeRepository::class),
            app(TimeframeTypeRepository::class),
            app(MarketTypeBacktestRunRepository::class),
            app(RecordMarketTypeBacktestPairResultAction::class),
        );

        $run = $action->execute([
            'market_type_id' => $pair->market_type_id,
            'timeframe_type_id' => $pair->prices()->value('timeframe_type_id'),
            'initial_capital' => '10000.00',
            'from' => '2026-10-10 00:00:00',
            'to' => '2026-10-11 00:00:00',
            'active_from' => '09:00',
            'active_until' => '17:00',
            'test_type' => 'market_type',
        ]);

        $this->assertSame('completed_with_failures', $run->status);
        $this->assertSame('failed', $run->pairRuns()->firstOrFail()->status);
    }

    private function createPairWithPrice(
        MarketType $marketType,
        string $base,
        string $quote,
        TimeframeType $timeframe,
        string $priceDate,
    ): MarketPair {
        $pair = MarketPair::create([
            'market_type_id' => $marketType->id,
            'base' => $base,
            'quote' => $quote,
            'contract_size' => '1',
            'tick_size' => '0.0001',
            'tick_value' => '1',
            'minimum_quantity' => '0.00000001',
            'quantity_step' => '0.00000001',
            'initial_margin_rate' => '0.01',
        ]);
        MarketPrice::create([
            'pair_id' => $pair->id,
            'timeframe_type_id' => $timeframe->id,
            'price_date' => $priceDate,
            'open' => '1.100000',
            'high' => '1.120000',
            'low' => '1.090000',
            'close' => '1.110000',
            'bid_open' => '1.099000',
            'bid_high' => '1.119000',
            'bid_low' => '1.089000',
            'bid_close' => '1.109000',
            'ask_open' => '1.101000',
            'ask_high' => '1.121000',
            'ask_low' => '1.091000',
            'ask_close' => '1.111000',
        ]);

        return $pair;
    }

    /**
     * @param  array<string, mixed>  $result
     * @param  array<string, mixed>  $performanceMetrics
     * @return array<string, mixed>
     */
    private function persistedEvaluationPage(
        array $result,
        int $successfulPairCount,
        array $performanceMetrics,
    ): array {
        $orders = $result['order_history'] ?? [];
        $decisions = $result['results'] ?? [];
        $cashFlowCount = count($result['cash_flows'] ?? []);
        $rejected = array_values(array_filter(
            $orders,
            static fn (array $order): bool => ! empty($order['portfolio_entry_rejected']),
        ));
        $accepted = array_values(array_filter(
            $orders,
            static fn (array $order): bool => empty($order['portfolio_entry_rejected']),
        ));
        unset($result['order_history'], $result['results'], $result['cash_flows']);
        $pageData = static fn (array $items, int $total): array => [
            'data' => array_slice($items, 0, 50),
            'total' => $total,
            'current_page' => 1,
            'per_page' => 50,
            'last_page' => max(1, (int) ceil($total / 50)),
        ];

        return [
            'result' => $result,
            'successful_pair_count' => $successfulPairCount,
            'performance_metrics' => $performanceMetrics,
            'orders' => $pageData($accepted, count($accepted)),
            'decisions' => $pageData($decisions, count($decisions)),
            'rejected_orders' => $pageData([], count($rejected)),
            'opened_order_count' => count($accepted),
            'closed_order_count' => count(array_filter(
                $orders,
                static fn (array $order): bool => ($order['close_date'] ?? null) !== null,
            )),
            'engine_rejected_order_count' => 0,
            'shared_rejected_order_count' => count($rejected),
            'evaluated_candle_count' => count($decisions),
            'cash_flow_count' => $cashFlowCount,
            'trade_cost_totals' => [],
            'total_additional_trade_costs' => 0.0,
            'cluster_count' => null,
            'selected_cluster' => null,
            'cluster_analysis' => [
                'orders' => count($accepted),
                'closed' => 0,
                'wins' => 0,
                'losses' => 0,
                'win_rate' => 0.0,
                'net_profit_loss' => 0.0,
                'capital_start' => (float) ($result['initial_capital'] ?? 0),
                'capital_end' => (float) ($result['ending_capital'] ?? 0),
            ],
            'capital_chart' => [
                'points' => '24.00,12.00 616.00,12.00',
                'minimum' => (float) ($result['initial_capital'] ?? 0),
                'maximum' => (float) ($result['ending_capital'] ?? 0),
                'start' => (float) ($result['initial_capital'] ?? 0),
                'end' => (float) ($result['ending_capital'] ?? 0),
            ],
        ];
    }

    /**
     * @param  array<string, mixed>  $overrides
     * @return array<string, mixed>
     */
    private function requestPayload(array $overrides): array
    {
        return array_merge([
            'test_type' => 'market_type',
            'market_type_id' => 1,
            'timeframe_type_id' => 1,
            'initial_capital' => '10000.00',
            'from' => '2026-10-10T00:00',
            'to' => '2026-10-11T00:00',
            'active_from' => '09:00',
            'active_until' => '17:00',
        ], $overrides);
    }

    private function createRun(MarketPair ...$pairs): MarketTypeBacktestRun
    {
        $run = MarketTypeBacktestRun::query()->create([
            'market_type_id' => $pairs[0]->market_type_id,
            'market_type_name' => 'Forex',
            'configuration' => [
                'timeframe_type_id' => 1,
                'timeframe_name' => '1h',
                'initial_capital' => '10000.00',
                'capital_mode' => 'shared',
                'from' => '2026-10-10 00:00:00',
                'to' => '2026-10-11 00:00:00',
                'active_from' => '09:00',
                'active_until' => '17:00',
            ],
            'total_pairs' => count($pairs),
            'status' => 'running',
            'started_at' => now(),
        ]);
        foreach ($pairs as $pair) {
            $run->pairRuns()->create([
                'pair_id' => $pair->id,
                'pair_name' => $pair->base.'/'.$pair->quote,
                'status' => 'pending',
            ]);
        }

        return $run;
    }
}
