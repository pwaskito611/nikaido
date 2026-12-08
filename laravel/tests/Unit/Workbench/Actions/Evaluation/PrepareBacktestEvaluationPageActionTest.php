<?php

declare(strict_types=1);

namespace Tests\Unit\Workbench\Actions\Evaluation;

use App\Feature\Evaluation\Action\AnalyzeBacktestResultsAction;
use App\Feature\Evaluation\Action\PrepareBacktestEvaluationPageAction;
use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisOptions;
use App\Feature\Evaluation\Request\BacktestResultsRequest;
use Tests\TestCase;

class PrepareBacktestEvaluationPageActionTest extends TestCase
{
    public function test_it_uses_the_complete_combined_result_for_persisted_analyses(): void
    {
        $options = BacktestAnalysisOptions::fromValidatedQuery([], null, 1);
        $persistedSource = ['runId' => 17, 'pairRunId' => null];
        $completeResult = [
            'pair' => 'Overall · Forex',
            'results' => [['candle' => ['price_date' => '2026-10-10 10:00:00']]],
            'order_history' => [['id' => 42, 'exit_fills' => []]],
            'cash_flows' => [['order_id' => 42, 'amount' => 5.0]],
        ];
        $analyze = \Mockery::mock(AnalyzeBacktestResultsAction::class);
        $analyze->shouldReceive('executePersistedOptionalAnalyses')
            ->once()
            ->with($options, $persistedSource, $completeResult)
            ->andReturn([
                'stressTest' => null,
                'spreadStressTest' => null,
                'monteCarlo' => null,
            ]);

        $request = \Mockery::mock(BacktestResultsRequest::class)->makePartial();
        $request->shouldReceive('toAnalysisOptions')->once()->andReturn($options);
        $request->shouldReceive('url')->andReturn('/workbench/tests/results');
        $request->shouldReceive('query')->andReturn([]);

        $page = [
            'result' => ['pair' => 'Overall · Forex'],
            'persisted_analysis_result' => $completeResult,
            'performance_metrics' => [
                'profitFactor' => null,
                'closedTradeCount' => 1,
                'averageDrawdownPercent' => 0.0,
                'maximumDrawdownPercent' => 0.0,
                'medianDrawdownPercent' => 0.0,
            ],
            'orders' => ['data' => [], 'total' => 0, 'per_page' => 10, 'current_page' => 1],
            'decisions' => ['data' => [], 'total' => 0, 'per_page' => 10, 'current_page' => 1],
            'rejected_orders' => ['data' => [], 'total' => 0, 'per_page' => 10, 'current_page' => 1],
            'evaluated_candle_count' => 0,
            'cash_flow_count' => 1,
            'opened_order_count' => 1,
            'closed_order_count' => 1,
            'engine_rejected_order_count' => 0,
            'shared_rejected_order_count' => 0,
            'trade_cost_totals' => [],
            'total_additional_trade_costs' => 0.0,
            'cluster_count' => null,
            'selected_cluster' => null,
            'cluster_analysis' => [],
            'capital_chart' => [],
        ];

        $prepared = (new PrepareBacktestEvaluationPageAction($analyze))->execute(
            $request,
            [],
            'analysis',
            'Results',
            'BACKTEST',
            '/backtests',
            persistedSource: $persistedSource,
            persistedPage: $page,
        );

        $this->assertSame(['pair' => 'Overall · Forex'], $prepared['backtest']);
        $this->assertArrayNotHasKey('persisted_analysis_result', $prepared);
    }
}
