<?php

declare(strict_types=1);

namespace Tests\Unit\Workbench\Actions\Evaluation;

use App\Feature\Backtest\Action\MarketTypeBacktests\LoadMarketTypeOverallResultAction;
use App\Feature\Backtest\Model\MarketTypeBacktestRun;
use App\Feature\Evaluation\Action\LoadMarketTypeOverallEvaluationAction;
use App\Feature\Evaluation\Repository\NormalizedOverallEvaluationPageRepository;
use App\Platform\Native\NativeEngine;
use App\Platform\Native\NoPersistedEvaluationResults;
use Symfony\Component\HttpKernel\Exception\HttpException;
use Tests\TestCase;

class LoadMarketTypeOverallEvaluationActionTest extends TestCase
{
    public function test_it_loads_one_bounded_native_evaluation_page(): void
    {
        $run = new MarketTypeBacktestRun([
            'market_type_name' => 'Forex',
            'configuration' => [
                'capital_mode' => 'shared',
                'initial_capital' => 1000,
            ],
        ]);
        $loader = \Mockery::mock(LoadMarketTypeOverallResultAction::class);
        $loader->shouldReceive('execute')
            ->once()
            ->with(17)
            ->andReturn(['run' => $run]);

        $combinedResult = [
            'pair' => 'Overall · Forex',
            'initial_capital' => 1000.0,
            'results' => [['candle' => ['price_date' => '2026-10-10 10:00:00']]],
            'order_history' => [['id' => 1]],
        ];
        $native = \Mockery::mock(NativeEngine::class);
        $native->shouldReceive('evaluate')
            ->once()
            ->with('persisted_overall_evaluation', [
                'run_id' => 17,
                'configuration_json' => json_encode(
                    $run->configuration,
                    JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION,
                ),
                'market_type_name' => 'Forex',
                'include_decisions' => false,
            ])
            ->andReturn([
                'result' => $combinedResult,
                'successful_pair_count' => 2,
            ]);
        $native->shouldReceive('evaluate')
            ->once()
            ->with('session_evaluation_page', [
                'result_json' => json_encode(
                    $combinedResult,
                    JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION,
                ),
                'page' => 1,
                'page_size' => 10,
                'cluster_count' => 0,
                'selected_cluster' => 1,
            ])
            ->andReturn([
                'result' => ['pair' => 'Overall · Forex', 'order_history' => []],
                'successful_pair_count' => 1,
                'performance_metrics' => [
                    'profitFactor' => 1.5,
                    'closedTradeCount' => 4,
                    'averageDrawdownPercent' => 2.0,
                    'maximumDrawdownPercent' => 4.0,
                    'medianDrawdownPercent' => 2.0,
                ],
                'orders' => ['data' => [], 'total' => 0, 'per_page' => 50, 'current_page' => 1, 'last_page' => 1],
                'decisions' => ['data' => [], 'total' => 0, 'per_page' => 50, 'current_page' => 1, 'last_page' => 1],
                'rejected_orders' => ['data' => [], 'total' => 0, 'per_page' => 50, 'current_page' => 1, 'last_page' => 1],
            ]);

        $normalizedPage = \Mockery::mock(NormalizedOverallEvaluationPageRepository::class);
        $normalizedPage->shouldReceive('orders')->once()->with(17, 1, 10)->andReturn([
            'data' => [],
            'total' => 0,
            'per_page' => 10,
            'current_page' => 1,
        ]);
        $normalizedPage->shouldReceive('decisions')->once()->with(17, 1, 10)->andReturn([
            'data' => [],
            'total' => 0,
            'per_page' => 10,
            'current_page' => 1,
        ]);
        $normalizedPage->shouldReceive('rejectedOrders')->once()->with(17, 1, 10)->andReturn([
            'data' => [],
            'total' => 0,
            'per_page' => 10,
            'current_page' => 1,
        ]);
        $normalizedPage->shouldReceive('evaluatedCandleCount')->once()->with(17)->andReturn(0);
        $normalizedPage->shouldReceive('engineRejectedOrderCount')->once()->with(17)->andReturn(0);
        $normalizedPage->shouldReceive('sharedRejectedOrderCount')->once()->with(17)->andReturn(0);

        $evaluation = (new LoadMarketTypeOverallEvaluationAction($loader, $normalizedPage, $native))
            ->execute(17);

        $this->assertSame(2, $evaluation['successfulPairCount']);
        $this->assertSame('Overall · Forex', $evaluation['result']['pair']);
        $this->assertSame(4, $evaluation['performanceMetrics']['closedTradeCount']);
        $this->assertSame(0, $evaluation['evaluationPage']['orders']['total']);
        $this->assertSame($combinedResult, $evaluation['evaluationPage']['persisted_analysis_result']);
        $this->assertSame([
            'runId' => 17,
            'pairRunId' => null,
            'configuration' => $run->configuration,
            'marketTypeName' => 'Forex',
        ], $evaluation['persistedSource']);
    }

    public function test_it_returns_conflict_when_no_pair_results_were_persisted(): void
    {
        $run = new MarketTypeBacktestRun([
            'market_type_name' => 'Forex',
            'configuration' => ['capital_mode' => 'separate'],
        ]);
        $loader = \Mockery::mock(LoadMarketTypeOverallResultAction::class);
        $loader->shouldReceive('execute')->once()->with(17)->andReturn(['run' => $run]);

        $normalizedPage = \Mockery::mock(NormalizedOverallEvaluationPageRepository::class);
        $native = \Mockery::mock(NativeEngine::class);
        $native->shouldReceive('evaluate')
            ->once()
            ->with('persisted_overall_evaluation', [
                'run_id' => 17,
                'configuration_json' => json_encode(
                    $run->configuration,
                    JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION,
                ),
                'market_type_name' => 'Forex',
                'include_decisions' => false,
            ])
            ->andThrow(new NoPersistedEvaluationResults('No results.'));

        try {
            (new LoadMarketTypeOverallEvaluationAction(
                $loader,
                $normalizedPage,
                $native,
            ))->execute(17);
            $this->fail('Expected an HTTP conflict for an empty persisted run.');
        } catch (HttpException $exception) {
            $this->assertSame(409, $exception->getStatusCode());
        }
    }
}
