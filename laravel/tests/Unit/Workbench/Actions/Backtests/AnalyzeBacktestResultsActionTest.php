<?php

declare(strict_types=1);

namespace Tests\Unit\Workbench\Actions\Backtests;

use App\Feature\Evaluation\Action\AnalyzeBacktestResultsAction;
use App\Feature\Evaluation\Config\MonteCarloSimulationConfig;
use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisDecision;
use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisInput;
use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisOptions;
use App\Feature\Evaluation\Process\BacktestClusterAnalysisProcess;
use App\Feature\Evaluation\Process\FluctuationStressTestProcess;
use App\Feature\Evaluation\Process\MonteCarloSimulationProcess;
use App\Feature\Evaluation\Process\SpreadStressTestProcess;
use App\Platform\Native\NativeEngine;
use Illuminate\Validation\ValidationException;
use Tests\TestCase;

class AnalyzeBacktestResultsActionTest extends TestCase
{
    public function test_it_selects_decisions_and_orders_for_requested_cluster(): void
    {
        $action = new AnalyzeBacktestResultsAction(
            new FluctuationStressTestProcess,
            new MonteCarloSimulationProcess,
            new BacktestClusterAnalysisProcess,
            new SpreadStressTestProcess,
        );

        $analysis = $action->execute(
            BacktestAnalysisInput::fromPersistedResult($this->backtest()),
            BacktestAnalysisOptions::fromValidatedQuery([], 2, 2),
        );

        $this->assertSame(2, $analysis->clusterCount->getOrNull());
        $this->assertSame(2, $analysis->selectedCluster->getOrNull());
        $this->assertSame([
            ['candle' => ['price_date' => '2026-10-12 10:02:00']],
            ['candle' => ['price_date' => '2026-10-12 10:03:00']],
        ], $analysis->decisions->map(
            static fn (BacktestAnalysisDecision $decision): array => $decision->toPresentationArray(),
        )->toArray());
        $this->assertTrue($analysis->orders->isEmpty());
        $this->assertSame(10000.0, $analysis->clusterAnalysis->capitalStart);
        $this->assertSame('24.00,12.00 616.00,12.00', $analysis->capitalChart->points);
    }

    public function test_it_rejects_monte_carlo_when_no_closed_trade_is_available(): void
    {
        $action = new AnalyzeBacktestResultsAction(
            new FluctuationStressTestProcess,
            new MonteCarloSimulationProcess,
            new BacktestClusterAnalysisProcess,
            new SpreadStressTestProcess,
        );

        $this->expectException(ValidationException::class);
        $action->execute(
            BacktestAnalysisInput::fromPersistedResult($this->backtest()),
            BacktestAnalysisOptions::fromValidatedQuery([
                'monte_carlo' => '1',
                'simulation_count' => 10,
                'method' => MonteCarloSimulationConfig::METHOD_SHUFFLE,
                'mc_initial_capital' => 10000,
                'risk_model' => MonteCarloSimulationConfig::RISK_MODEL_FIXED_MONETARY_PL,
                'drawdown_threshold' => 20,
            ], null, 1),
        );
    }

    public function test_persisted_pair_monte_carlo_passes_only_persisted_identifiers_to_native_process(): void
    {
        $process = $this->createMock(MonteCarloSimulationProcess::class);
        $process->expects($this->once())
            ->method('executePersistedPair')
            ->with(
                27,
                39,
                $this->callback(
                    static fn (MonteCarloSimulationConfig $config): bool => $config->method === MonteCarloSimulationConfig::METHOD_BOOTSTRAP,
                ),
            )
            ->willThrowException(new \LogicException('Persisted native route reached.'));
        $action = new AnalyzeBacktestResultsAction(
            new FluctuationStressTestProcess,
            $process,
            new BacktestClusterAnalysisProcess,
            new SpreadStressTestProcess,
        );

        $this->expectExceptionMessage('Persisted native route reached.');
        $action->execute(
            BacktestAnalysisInput::fromPersistedResult($this->backtest()),
            BacktestAnalysisOptions::fromValidatedQuery([
                'monte_carlo' => '1',
                'simulation_count' => 10,
                'method' => MonteCarloSimulationConfig::METHOD_BOOTSTRAP,
                'mc_initial_capital' => 10000,
                'risk_model' => MonteCarloSimulationConfig::RISK_MODEL_FIXED_MONETARY_PL,
                'drawdown_threshold' => 20,
            ], null, 1),
            [
                'profitFactor' => null,
                'closedTradeCount' => 0,
                'averageDrawdownPercent' => 0.0,
                'maximumDrawdownPercent' => 0.0,
                'medianDrawdownPercent' => 0.0,
            ],
            persistedSource: ['runId' => 27, 'pairRunId' => 39],
        );
    }

    public function test_persisted_overall_monte_carlo_passes_run_metadata_to_native_process(): void
    {
        $process = $this->createMock(MonteCarloSimulationProcess::class);
        $process->expects($this->once())
            ->method('executePersistedOverall')
            ->with(
                27,
                ['capital_mode' => 'shared'],
                'Forex',
                $this->callback(
                    static fn (MonteCarloSimulationConfig $config): bool => $config->method === MonteCarloSimulationConfig::METHOD_BOOTSTRAP,
                ),
            )
            ->willThrowException(new \LogicException('Persisted overall native route reached.'));
        $action = new AnalyzeBacktestResultsAction(
            new FluctuationStressTestProcess,
            $process,
            new BacktestClusterAnalysisProcess,
            new SpreadStressTestProcess,
        );

        $this->expectExceptionMessage('Persisted overall native route reached.');
        $action->executePersistedOptionalAnalyses(
            BacktestAnalysisOptions::fromValidatedQuery([
                'monte_carlo' => '1',
                'simulation_count' => 10,
                'method' => MonteCarloSimulationConfig::METHOD_BOOTSTRAP,
                'mc_initial_capital' => 10000,
                'risk_model' => MonteCarloSimulationConfig::RISK_MODEL_FIXED_MONETARY_PL,
                'drawdown_threshold' => 20,
            ], null, 1),
            [
                'runId' => 27,
                'pairRunId' => null,
                'configuration' => ['capital_mode' => 'shared'],
                'marketTypeName' => 'Forex',
            ],
            ['results' => [], 'order_history' => []],
        );
    }

    public function test_persisted_pair_fluctuation_stress_passes_only_persisted_identifiers_to_native_process(): void
    {
        $process = $this->createMock(FluctuationStressTestProcess::class);
        $process->expects($this->once())
            ->method('executePersistedPair')
            ->with(27, 39, 0.5, null, null)
            ->willThrowException(new \LogicException('Persisted stress route reached.'));
        $action = new AnalyzeBacktestResultsAction(
            $process,
            new MonteCarloSimulationProcess,
            new BacktestClusterAnalysisProcess,
            new SpreadStressTestProcess,
        );

        $this->expectExceptionMessage('Persisted stress route reached.');
        $action->execute(
            BacktestAnalysisInput::fromPersistedResult($this->backtest()),
            BacktestAnalysisOptions::fromValidatedQuery(['stress_x' => 0.5], null, 1),
            persistedSource: ['runId' => 27, 'pairRunId' => 39],
        );
    }

    public function test_persisted_overall_spread_stress_passes_the_prepared_result_to_native_process(): void
    {
        $native = $this->createMock(NativeEngine::class);
        $native->expects($this->once())
            ->method('evaluate')
            ->with('persisted_spread_stress', [
                'result_json' => $this->callback(
                    static fn (string $json): bool => json_decode($json, true) === [
                        'result' => [
                            'pair' => 'EUR/USD',
                            'initial_capital' => 10000.0,
                            'results' => [],
                            'order_history' => [],
                        ],
                    ],
                ),
                'addition_pips' => 0.5,
                'synthetic' => true,
                'output_capacity_limit' => 32 * 1024 * 1024,
            ])
            ->willThrowException(new \LogicException('Persisted spread route reached.'));
        $action = new AnalyzeBacktestResultsAction(
            new FluctuationStressTestProcess,
            new MonteCarloSimulationProcess,
            new BacktestClusterAnalysisProcess,
            new SpreadStressTestProcess($native),
        );

        $this->expectExceptionMessage('Persisted spread route reached.');
        $action->execute(
            BacktestAnalysisInput::fromPersistedResult($this->backtest()),
            BacktestAnalysisOptions::fromValidatedQuery([
                'spread_addition_pips' => '0.5',
                'synthetic_spread' => '1',
            ], null, 1),
            persistedSource: [
                'runId' => 27,
                'pairRunId' => null,
                'configuration' => ['capital_mode' => 'shared'],
                'marketTypeName' => 'Forex',
            ],
            persistedEvaluationResult: [
                'pair' => 'EUR/USD',
                'initial_capital' => 10000.0,
                'results' => [],
                'order_history' => [],
            ],
        );
    }

    public function test_it_runs_spread_stress_when_spread_options_are_requested(): void
    {
        $action = new AnalyzeBacktestResultsAction(
            new FluctuationStressTestProcess,
            new MonteCarloSimulationProcess,
            new BacktestClusterAnalysisProcess,
            new SpreadStressTestProcess,
        );

        $analysis = $action->execute(
            BacktestAnalysisInput::fromPersistedResult($this->backtest()),
            BacktestAnalysisOptions::fromValidatedQuery([
                'spread_addition_pips' => '1.0',
                'synthetic_spread' => '1',
            ], null, 1),
        );

        $this->assertTrue($analysis->spreadStressTest->isSome());
        $this->assertSame(1.0, $analysis->spreadStressTest->getOrElseThrow(new \LogicException)->additionPips);
    }

    public function test_it_returns_a_validation_error_when_spread_data_is_missing_and_synthetic_mode_is_off(): void
    {
        $action = new AnalyzeBacktestResultsAction(
            new FluctuationStressTestProcess,
            new MonteCarloSimulationProcess,
            new BacktestClusterAnalysisProcess,
            new SpreadStressTestProcess,
        );

        $this->expectException(ValidationException::class);
        $this->expectExceptionMessage('Bid/ask spread observations are unavailable');

        $action->execute(
            BacktestAnalysisInput::fromPersistedResult($this->backtest()),
            BacktestAnalysisOptions::fromValidatedQuery([
                'spread_addition_pips' => '1.0',
            ], null, 1),
        );
    }

    public function test_it_includes_realized_partial_exit_fills_in_pnl_and_capital_movement(): void
    {
        $action = new AnalyzeBacktestResultsAction(
            new FluctuationStressTestProcess,
            new MonteCarloSimulationProcess,
            new BacktestClusterAnalysisProcess,
            new SpreadStressTestProcess,
        );
        $backtest = $this->backtest();
        $backtest['order_history'] = [[
            'id' => 1,
            'signal' => 'long',
            'open_date' => '2026-10-12 10:00:00',
            'close_date' => null,
            'profit_loss' => null,
            'realized_profit_loss' => -5.0,
            'capital_after_close' => null,
            'exit_fills' => [[
                'date' => '2026-10-12 10:01:00',
                'profit_loss' => -5.0,
                'capital_after' => 9995.0,
            ]],
        ]];

        $analysis = $action->execute(
            BacktestAnalysisInput::fromPersistedResult($backtest),
            BacktestAnalysisOptions::fromValidatedQuery([], null, 1),
        );

        $this->assertSame(-5.0, $analysis->clusterAnalysis->netProfitLoss);
        $this->assertSame(9995.0, $analysis->clusterAnalysis->capitalEnd);
        $this->assertSame(9995.0, $analysis->capitalChart->end);
    }

    public function test_it_includes_orders_with_exit_fills_inside_the_selected_cluster(): void
    {
        $action = new AnalyzeBacktestResultsAction(
            new FluctuationStressTestProcess,
            new MonteCarloSimulationProcess,
            new BacktestClusterAnalysisProcess,
            new SpreadStressTestProcess,
        );
        $backtest = $this->backtest();
        $backtest['order_history'] = [[
            'id' => 1,
            'signal' => 'long',
            'open_date' => '2026-10-12 10:00:00',
            'close_date' => null,
            'profit_loss' => null,
            'realized_profit_loss' => 8.0,
            'capital_after_close' => null,
            'exit_fills' => [[
                'date' => '2026-10-12 10:02:00',
                'profit_loss' => 8.0,
                'capital_after' => 10008.0,
            ]],
        ]];

        $analysis = $action->execute(
            BacktestAnalysisInput::fromPersistedResult($backtest),
            BacktestAnalysisOptions::fromValidatedQuery([], 2, 2),
        );

        $this->assertCount(1, $analysis->orders);
        $this->assertSame(8.0, $analysis->clusterAnalysis->netProfitLoss);
        $this->assertSame(10008.0, $analysis->capitalChart->end);
    }

    public function test_it_calculates_profit_factor_and_drawdown_percentages_from_full_equity_history(): void
    {
        $action = new AnalyzeBacktestResultsAction(
            new FluctuationStressTestProcess,
            new MonteCarloSimulationProcess,
            new BacktestClusterAnalysisProcess,
            new SpreadStressTestProcess,
        );
        $backtest = $this->backtest();
        $backtest['initial_capital'] = 1000.0;
        $backtest['order_history'] = [];

        foreach ([
            ['profit_loss' => 100.0, 'capital' => 1100.0],
            ['profit_loss' => -55.0, 'capital' => 1045.0],
            ['profit_loss' => -110.0, 'capital' => 935.0],
            ['profit_loss' => 55.0, 'capital' => 990.0],
        ] as $index => $trade) {
            $date = sprintf('2026-10-12 10:%02d:00', $index + 1);
            $backtest['order_history'][] = [
                'id' => $index + 1,
                'signal' => $trade['profit_loss'] > 0 ? 'long' : 'short',
                'open_date' => sprintf('2026-10-12 09:%02d:00', $index + 1),
                'close_date' => $date,
                'profit_loss' => $trade['profit_loss'],
                'realized_profit_loss' => $trade['profit_loss'],
                'capital_at_open' => 1000.0,
                'capital_after_close' => $trade['capital'],
                'exit_fills' => $index === 0 ? [] : [[
                    'date' => $date,
                    'profit_loss' => $trade['profit_loss'],
                    'capital_after' => $trade['capital'],
                ]],
            ];
        }
        $backtest['order_history'][] = [
            'id' => 5,
            'signal' => 'long',
            'open_date' => '2026-10-12 09:05:00',
            'close_date' => '2026-10-12 10:05:00',
            'profit_loss' => 1000.0,
            'realized_profit_loss' => 1000.0,
            'capital_at_open' => 1000.0,
            'capital_after_close' => 100.0,
            'portfolio_entry_rejected' => true,
            'exit_fills' => [],
        ];

        $analysis = $action->execute(
            BacktestAnalysisInput::fromPersistedResult($backtest),
            BacktestAnalysisOptions::fromValidatedQuery([], null, 1),
        );

        $this->assertSame(4, $analysis->closedTradeCount);
        $this->assertSame(155 / 165, $analysis->profitFactor);
        $this->assertEqualsWithDelta(10.0, $analysis->averageDrawdownPercent, 0.000001);
        $this->assertEqualsWithDelta(15.0, $analysis->maximumDrawdownPercent, 0.000001);
        $this->assertEqualsWithDelta(10.0, $analysis->medianDrawdownPercent, 0.000001);
    }

    /**
     * @return array<string, mixed>
     */
    private function backtest(): array
    {
        return [
            'initial_capital' => 10000.0,
            'results' => [
                ['candle' => ['price_date' => '2026-10-12 10:00:00']],
                ['candle' => ['price_date' => '2026-10-12 10:01:00']],
                ['candle' => ['price_date' => '2026-10-12 10:02:00']],
                ['candle' => ['price_date' => '2026-10-12 10:03:00']],
            ],
            'order_history' => [],
        ];
    }
}
