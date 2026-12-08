<?php

declare(strict_types=1);

namespace Tests\Unit\Feature\Evaluation;

use App\Feature\Evaluation\Action\AnalyzeBacktestResultsAction;
use App\Feature\Evaluation\Action\PrepareBacktestEvaluationPageAction;
use App\Feature\Evaluation\Process\BacktestClusterAnalysisProcess;
use App\Feature\Evaluation\Process\FluctuationStressTestProcess;
use App\Feature\Evaluation\Process\MonteCarloSimulationProcess;
use App\Feature\Evaluation\Process\SpreadStressTestProcess;
use App\Feature\Evaluation\Request\BacktestResultsRequest;
use Illuminate\Support\Facades\Validator;
use Tests\TestCase;

class PrepareBacktestEvaluationPageActionTest extends TestCase
{
    public function test_it_prepares_native_persisted_page_without_full_history(): void
    {
        $action = new PrepareBacktestEvaluationPageAction(new AnalyzeBacktestResultsAction(
            new FluctuationStressTestProcess,
            new MonteCarloSimulationProcess,
            new BacktestClusterAnalysisProcess,
            new SpreadStressTestProcess,
        ));
        $request = BacktestResultsRequest::create('/workbench/tests/results?page=2', 'GET');
        $request->setValidator(Validator::make($request->all(), $request->rules()));
        $nativePage = [
            'result' => [
                'pair' => 'EUR/USD',
                'timeframe' => '1h',
                'from' => '2026-10-12 00:00:00',
                'to' => '2026-10-12 23:59:59',
                'initial_capital' => 1000.0,
                'ending_capital' => 1005.0,
                'execution_config' => ['trade_costs' => ['enabled' => false, 'components' => []]],
            ],
            'performance_metrics' => [
                'profitFactor' => 1.5,
                'closedTradeCount' => 1,
                'averageDrawdownPercent' => 0.5,
                'maximumDrawdownPercent' => 1.0,
                'medianDrawdownPercent' => 0.5,
            ],
            'orders' => [
                'data' => [[
                    'id' => 1,
                    'open_date' => '2026-10-12 09:00:00',
                    'close_date' => null,
                    'exit_fills' => [],
                ]],
                'total' => 51,
                'per_page' => 50,
                'current_page' => 2,
            ],
            'decisions' => [
                'data' => [[
                    'candle' => ['price_date' => '2026-10-12 10:00:00'],
                    'signal' => 'none',
                ]],
                'total' => 51,
                'per_page' => 50,
                'current_page' => 2,
            ],
            'rejected_orders' => [
                'data' => [[
                    'pair' => 'EUR/USD',
                    'order_id' => null,
                    'date' => '2026-10-12 10:00:00',
                    'signal' => 'long',
                    'quantity' => 1,
                    'quantity_unit' => 'units',
                    'reason' => 'below_minimum_quantity',
                    'source' => 'engine',
                ]],
                'total' => 51,
                'per_page' => 50,
                'current_page' => 2,
            ],
            'cluster_count' => null,
            'selected_cluster' => null,
            'cluster_analysis' => [
                'orders' => 1,
                'closed' => 0,
                'wins' => 0,
                'losses' => 0,
                'win_rate' => 0.0,
                'net_profit_loss' => 5.0,
                'capital_start' => 1000.0,
                'capital_end' => 1005.0,
            ],
            'capital_chart' => [
                'points' => '24.00,12.00 616.00,12.00',
                'minimum' => 1000.0,
                'maximum' => 1005.0,
                'start' => 1000.0,
                'end' => 1005.0,
            ],
            'evaluated_candle_count' => 2,
            'cash_flow_count' => 0,
            'opened_order_count' => 2,
            'closed_order_count' => 1,
            'engine_rejected_order_count' => 1,
            'shared_rejected_order_count' => 0,
            'trade_cost_totals' => [],
            'total_additional_trade_costs' => 0.0,
        ];

        $page = $action->execute(
            $request,
            $nativePage['result'],
            '/workbench/tests/results',
            'Pair results',
            'BACKTEST',
            '/workbench/tests',
            performanceMetrics: $nativePage['performance_metrics'],
            persistedSource: ['runId' => 7, 'pairRunId' => 9],
            persistedPage: $nativePage,
        );

        $this->assertArrayNotHasKey('order_history', $page['backtest']);
        $this->assertSame(1, $page['orders'][0]['id']);
        $this->assertSame(51, $page['orderPaginator']->total());
        $this->assertSame(2, $page['orderPaginator']->currentPage());
        $this->assertSame(51, $page['decisions']->total());
        $this->assertSame(51, $page['rejectedOrderCount']);
        $this->assertSame(1, $page['engineRejectedOrderCount']);
        $this->assertSame(1005.0, $page['clusterAnalysis']['capital_end']);
    }

    public function test_it_prepares_cost_summaries_and_paginates_decisions(): void
    {
        $action = new PrepareBacktestEvaluationPageAction(new AnalyzeBacktestResultsAction(
            new FluctuationStressTestProcess,
            new MonteCarloSimulationProcess,
            new BacktestClusterAnalysisProcess,
            new SpreadStressTestProcess,
        ));
        $request = BacktestResultsRequest::create(
            '/workbench/tests/results?page=2&spread_addition_pips=1&synthetic_spread=1',
            'GET',
        );
        $request->setValidator(Validator::make($request->all(), $request->rules()));

        $page = $action->execute(
            $request,
            $this->backtestResult(),
            '/workbench/tests/results',
            'Test results',
            'RESEARCH / BACKTEST COMPLETE',
            '/workbench/tests/create',
        );

        $this->assertSame(1, $page['openedOrderCount']);
        $this->assertSame(2, $page['rejectedOrderCount']);
        $this->assertCount(0, $page['rejectedOrders']);
        $this->assertSame(1, $page['engineRejectedOrderCount']);
        $this->assertSame(1, $page['sharedRejectedOrderCount']);
        $this->assertTrue($page['spreadStressTest']['synthetic']);
        $this->assertCount(0, $page['orders']);
        $this->assertSame(1, $page['orderPaginator']->total());
        $this->assertSame(1, $page['closedOrderCount']);
        $this->assertSame(['commission' => 2.5, 'exchange_fee' => 1.25], $page['tradeCostTotals']);
        $this->assertSame(3.75, $page['totalAdditionalTradeCosts']);
        $this->assertSame('commission', $page['modeledCostLabels']);
        $this->assertSame(2, $page['decisions']->currentPage());
        $this->assertSame(60, $page['decisions']->total());
        $this->assertSame(9, $page['evaluatedCandleCount']);
        $this->assertCount(10, $page['decisions']->items());
        $this->assertSame('/workbench/tests/results', $page['analysisAction']);
        $this->assertSame('Test results', $page['resultsTitle']);
        $this->assertSame('/workbench/tests/create', $page['returnUrl']);

        $pageForView = $page;
        $pageForView['orders'] = [[
            'id' => 1,
            'signal' => 'long',
            'open_date' => '2026-10-12 09:00:00',
            'close_date' => null,
            'entry_price' => 1.25,
            'entry_price_source' => 'midpoint',
            'stop_loss' => 1.2,
            'take_profit' => 1.4,
            'risk_amount' => 10.0,
            'capital_at_open' => 1000.0,
            'requested_risk_amount' => 10.0,
            'position_size' => 0.01,
            'requested_position_size' => 0.01,
            'strategy_quantity' => 0.01,
            'quantity_unit' => 'lot',
            'quantity_multiplier' => 100000.0,
            'remaining_position_size' => 0.01,
            'remaining_entry_quantity' => 0.0,
            'profit_loss' => null,
            'realized_profit_loss' => 0.0,
            'capital_after_close' => null,
            'exit_fills' => [],
            'close_price' => null,
            'close_reason' => null,
        ]];
        $this->withViewErrors([])
            ->view('workbench.tests.results', $pageForView)
            ->assertSee('NEAREST TO SL')
            ->assertSee('Rejected orders')
            ->assertSee('Spread Stress Test')
            ->assertSee('synthetic mode enabled');
    }

    /**
     * @return array<string, mixed>
     */
    private function backtestResult(): array
    {
        return [
            'pair' => 'EUR/USD',
            'timeframe' => '1h',
            'from' => '2026-10-12 00:00:00',
            'to' => '2026-10-12 23:59:59',
            'initial_capital' => 1000.0,
            'ending_capital' => 1005.0,
            'results' => array_map(
                static fn (int $index): array => [
                    'candle' => [
                        'price_date' => sprintf('2026-10-12 10:%02d:00', intdiv($index, 7)),
                    ],
                    'signal' => $index === 59 ? 'long' : 'none',
                    'quantity' => $index === 59 ? 1.0 : null,
                    'stop_loss' => null,
                    'take_profit' => null,
                    'entry_order_status' => $index === 59 ? 'rejected' : null,
                    'entry_rejection_reason' => $index === 59 ? 'below_minimum_quantity' : null,
                ],
                range(0, 59),
            ),
            'order_history' => [
                [
                    'id' => 1,
                    'signal' => 'long',
                    'open_date' => '2026-10-12 09:00:00',
                    'close_date' => '2026-10-12 10:00:00',
                    'profit_loss' => 5.0,
                    'realized_profit_loss' => 5.0,
                    'capital_at_open' => 1000.0,
                    'capital_after_close' => 1005.0,
                    'trade_costs' => [
                        'commission' => 2.5,
                        'exchange_fee' => 1.25,
                    ],
                    'exit_fills' => [],
                ],
                [
                    'id' => 2,
                    'signal' => 'long',
                    'open_date' => '2026-10-12 09:01:00',
                    'close_date' => null,
                    'portfolio_entry_rejected' => true,
                    'portfolio_rejection_reason' => 'insufficient_shared_initial_margin',
                    'trade_costs' => [],
                    'exit_fills' => [],
                ],
            ],
            'execution_config' => [
                'slippage_enabled' => false,
                'slippage_pips' => 0.0,
                'slippage_pip_size' => null,
                'partial_fill_enabled' => false,
                'partial_fill_mode' => 'fixed',
                'partial_fill_ratio' => 1.0,
                'unfilled_order_policy' => 'keep',
                'include_cash_flows' => false,
                'trade_costs' => [
                    'enabled' => true,
                    'components' => [
                        'commission' => ['enabled' => true],
                        'exchange_fee' => ['enabled' => false],
                    ],
                ],
            ],
        ];
    }
}
