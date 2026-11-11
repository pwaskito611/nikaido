<?php

declare(strict_types=1);

namespace App\Feature\Evaluation\Action;

use App\Feature\Evaluation\Config\MonteCarloSimulationConfig;
use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisInput;
use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisOptions;
use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisOrder;
use App\Feature\Evaluation\Data\BacktestResultsAnalysis;
use App\Feature\Evaluation\Data\FluctuationStressTestResult;
use App\Feature\Evaluation\Data\MonteCarloSimulationResult;
use App\Feature\Evaluation\Data\MonteCarloTrade;
use App\Feature\Evaluation\Data\SpreadStressTestResult;
use App\Feature\Evaluation\Process\BacktestClusterAnalysisProcess;
use App\Feature\Evaluation\Process\FluctuationStressTestProcess;
use App\Feature\Evaluation\Process\MonteCarloSimulationProcess;
use App\Feature\Evaluation\Process\SpreadStressTestProcess;
use App\Feature\Evaluation\Request\BacktestResultsRequest;
use App\Platform\Native\EvaluationWorkloadLimitExceeded;
use App\Platform\Native\InvalidPersistedEvaluationTrade;
use App\Platform\Native\InvalidPersistedMonteCarloConfiguration;
use App\Platform\Native\InvalidPersistedStressTestInput;
use App\Platform\Native\NativeEngine;
use App\Platform\Native\NoClosedEvaluationTrades;
use App\Platform\Native\NoObservedSpread;
use App\Platform\Native\NoPersistedEvaluationResults;
use Exact\Collection\Vec;
use Illuminate\Validation\ValidationException;
use Symfony\Component\HttpKernel\Exception\NotFoundHttpException;

class AnalyzeBacktestResultsAction
{
    public function __construct(
        private readonly FluctuationStressTestProcess $runStressTest,
        private readonly MonteCarloSimulationProcess $runMonteCarlo,
        private readonly BacktestClusterAnalysisProcess $analyzeCluster,
        private readonly SpreadStressTestProcess $runSpreadStress,
        private readonly NativeEngine $native = new NativeEngine,
    ) {}

    public function execute(
        BacktestAnalysisInput $input,
        BacktestAnalysisOptions $options,
        ?array $persistedPerformanceMetrics = null,
        ?array $persistedSource = null,
    ): BacktestResultsAnalysis {
        $stressTest = $options->stressParameter->map(
            function (float $parameter) use ($input, $persistedSource): FluctuationStressTestResult {
                if ($persistedSource !== null) {
                    try {
                        return $this->runStressTest->executePersistedPair(
                            $persistedSource['runId'],
                            $persistedSource['pairRunId'],
                            $parameter,
                            $persistedSource['configuration'] ?? null,
                            $persistedSource['marketTypeName'] ?? null,
                        );
                    } catch (NoPersistedEvaluationResults $exception) {
                        throw new NotFoundHttpException('Persisted pair result was not found.', $exception);
                    } catch (InvalidPersistedStressTestInput $exception) {
                        throw ValidationException::withMessages(['stress_parameter' => $exception->getMessage()]);
                    }
                }

                return $this->runStressTest->execute(
                    $input->stressTestInput->getOrElseThrow(
                        new \LogicException('Stress-test input must be parsed when a stress parameter is provided.'),
                    ),
                    $parameter,
                );
            },
        );
        $monteCarlo = $options->monteCarloConfig->map(
            fn (MonteCarloSimulationConfig $config): MonteCarloSimulationResult => $this->runMonteCarloAnalysis(
                $input->orders,
                $config,
                $persistedSource,
            ),
        );
        $spreadStressTest = $options->spreadAdditionPips->map(
            function (float $additionPips) use ($input, $options, $persistedSource): SpreadStressTestResult {
                try {
                    if ($persistedSource !== null) {
                        return $this->runSpreadStress->executePersisted(
                            $persistedSource['runId'],
                            $persistedSource['pairRunId'],
                            $additionPips,
                            $options->syntheticSpread,
                            $persistedSource['configuration'] ?? null,
                            $persistedSource['marketTypeName'] ?? null,
                        );
                    }

                    return $this->runSpreadStress->execute(
                        $input,
                        $additionPips,
                        $options->syntheticSpread,
                    );
                } catch (NoPersistedEvaluationResults $exception) {
                    throw new NotFoundHttpException('Persisted pair result was not found.', $exception);
                } catch (NoObservedSpread|EvaluationWorkloadLimitExceeded $exception) {
                    throw ValidationException::withMessages([
                        'spread_addition_pips' => $exception->getMessage(),
                    ]);
                } catch (\UnexpectedValueException $exception) {
                    throw ValidationException::withMessages([
                        'spread_addition_pips' => $exception->getMessage(),
                    ]);
                }
            },
        );
        $cluster = $this->analyzeCluster->execute($input, $options);
        $performanceMetrics = $persistedPerformanceMetrics ?? $this->performanceMetrics($input);

        return new BacktestResultsAnalysis(
            decisions: $cluster->decisions,
            orders: $cluster->orders,
            clusterCount: $options->clusterCount,
            selectedCluster: $options->clusterCount->map(
                static fn (int $_): int => $options->selectedCluster,
            ),
            clusterAnalysis: $cluster->summary,
            capitalChart: $cluster->capitalChart,
            profitFactor: $performanceMetrics['profitFactor'],
            closedTradeCount: $performanceMetrics['closedTradeCount'],
            averageDrawdownPercent: $performanceMetrics['averageDrawdownPercent'],
            maximumDrawdownPercent: $performanceMetrics['maximumDrawdownPercent'],
            medianDrawdownPercent: $performanceMetrics['medianDrawdownPercent'],
            stressTest: $stressTest,
            monteCarlo: $monteCarlo,
            spreadStressTest: $spreadStressTest,
        );
    }

    /**
     * Run optional persisted-pair analyses without constructing complete
     * histories in PHP. The persisted page operation supplies the page data.
     *
     * @param  array{runId: int, pairRunId: int|null, configuration?: array<string, mixed>, marketTypeName?: string}  $persistedSource
     * @return array{stressTest: ?array<string, mixed>, spreadStressTest: ?array<string, mixed>, monteCarlo: ?array<string, mixed>}
     */
    public function executePersistedOptionalAnalyses(
        BacktestAnalysisOptions $options,
        array $persistedSource,
    ): array {
        $pairRunId = $persistedSource['pairRunId'];
        $nativePairRunId = $pairRunId ?? 0;

        $stressTest = $options->stressParameter->map(
            function (float $parameter) use ($persistedSource, $nativePairRunId): FluctuationStressTestResult {
                try {
                    return $this->runStressTest->executePersistedPair(
                        $persistedSource['runId'],
                        $nativePairRunId,
                        $parameter,
                        $persistedSource['configuration'] ?? null,
                        $persistedSource['marketTypeName'] ?? null,
                    );
                } catch (NoPersistedEvaluationResults $exception) {
                    throw new NotFoundHttpException('Persisted pair result was not found.', $exception);
                } catch (InvalidPersistedStressTestInput $exception) {
                    throw ValidationException::withMessages(['stress_parameter' => $exception->getMessage()]);
                }
            },
        );
        $monteCarlo = $options->monteCarloConfig->map(
            function (MonteCarloSimulationConfig $config) use ($persistedSource, $pairRunId): MonteCarloSimulationResult {
                try {
                    if ($pairRunId === null) {
                        return $this->runMonteCarlo->executePersistedOverall(
                            $persistedSource['runId'],
                            $persistedSource['configuration'] ?? [],
                            $persistedSource['marketTypeName'] ?? '',
                            $config,
                        );
                    }

                    return $this->runMonteCarlo->executePersistedPair(
                        $persistedSource['runId'],
                        $pairRunId,
                        $config,
                    );
                } catch (NoPersistedEvaluationResults $exception) {
                    throw new NotFoundHttpException('Persisted evaluation results were not found.', $exception);
                } catch (NoClosedEvaluationTrades $exception) {
                    throw ValidationException::withMessages(['monte_carlo' => $exception->getMessage()]);
                } catch (InvalidPersistedEvaluationTrade $exception) {
                    throw ValidationException::withMessages(['monte_carlo' => $exception->getMessage()]);
                } catch (InvalidPersistedMonteCarloConfiguration $exception) {
                    throw ValidationException::withMessages(['trades_per_simulation' => $exception->getMessage()]);
                } catch (EvaluationWorkloadLimitExceeded $exception) {
                    throw ValidationException::withMessages(['simulation_count' => $exception->getMessage()]);
                }
            },
        );
        $spreadStressTest = $options->spreadAdditionPips->map(
            function (float $additionPips) use ($options, $persistedSource, $pairRunId): SpreadStressTestResult {
                try {
                    return $this->runSpreadStress->executePersisted(
                        $persistedSource['runId'],
                        $pairRunId,
                        $additionPips,
                        $options->syntheticSpread,
                        $persistedSource['configuration'] ?? null,
                        $persistedSource['marketTypeName'] ?? null,
                    );
                } catch (NoPersistedEvaluationResults $exception) {
                    throw new NotFoundHttpException('Persisted pair result was not found.', $exception);
                } catch (NoObservedSpread|EvaluationWorkloadLimitExceeded $exception) {
                    throw ValidationException::withMessages([
                        'spread_addition_pips' => $exception->getMessage(),
                    ]);
                } catch (\UnexpectedValueException $exception) {
                    throw ValidationException::withMessages([
                        'spread_addition_pips' => $exception->getMessage(),
                    ]);
                }
            },
        );

        return [
            'stressTest' => $stressTest->map(
                static fn (FluctuationStressTestResult $result): array => $result->toArray(),
            )->getOrNull(),
            'spreadStressTest' => $spreadStressTest->map(
                static fn (SpreadStressTestResult $result): array => $result->toArray(),
            )->getOrNull(),
            'monteCarlo' => $monteCarlo->map(
                static fn (MonteCarloSimulationResult $result): array => $result->toArray(),
            )->getOrNull(),
        ];
    }

    /**
     * @param  array<string, mixed>  $result
     * @return array<string, mixed>
     */
    public function executeSessionEvaluationPage(
        BacktestResultsRequest $request,
        array $result,
    ): array {
        $options = $request->toAnalysisOptions();

        return $this->native->evaluate('session_evaluation_page', [
            'result_json' => json_encode(
                $result,
                JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION,
            ),
            'page' => (int) ($request->validated('page') ?? 1),
            'page_size' => 10,
            'cluster_count' => $options->clusterCount->getOrNull() ?? 0,
            'selected_cluster' => $options->selectedCluster,
        ]);
    }

    /**
     * @param  array<string, mixed>  $result
     * @return array{stressTest: ?array<string, mixed>, spreadStressTest: ?array<string, mixed>, monteCarlo: ?array<string, mixed>}
     */
    public function executeSessionOptionalAnalyses(
        BacktestAnalysisOptions $options,
        array $result,
    ): array {
        $stressTest = $options->stressParameter->map(
            function (float $parameter) use ($result): FluctuationStressTestResult {
                try {
                    return $this->runStressTest->executeSessionResult($result, $parameter);
                } catch (InvalidPersistedStressTestInput $exception) {
                    throw ValidationException::withMessages([
                        'stress_x' => $exception->getMessage(),
                    ]);
                }
            },
        );
        $spreadStressTest = $options->spreadAdditionPips->map(
            function (float $additionPips) use ($options, $result): SpreadStressTestResult {
                try {
                    return $this->runSpreadStress->executeSessionResult(
                        $result,
                        $additionPips,
                        $options->syntheticSpread,
                    );
                } catch (NoObservedSpread|EvaluationWorkloadLimitExceeded $exception) {
                    throw ValidationException::withMessages([
                        'spread_addition_pips' => $exception->getMessage(),
                    ]);
                }
            },
        );
        $monteCarlo = $options->monteCarloConfig->map(
            function (MonteCarloSimulationConfig $config) use ($result): MonteCarloSimulationResult {
                return $this->runMonteCarloAnalysis(
                    $this->sessionOrders($result),
                    $config,
                    null,
                );
            },
        );

        return [
            'stressTest' => $stressTest->map(
                static fn (FluctuationStressTestResult $analysis): array => $analysis->toArray(),
            )->getOrNull(),
            'spreadStressTest' => $spreadStressTest->map(
                static fn (SpreadStressTestResult $analysis): array => $analysis->toArray(),
            )->getOrNull(),
            'monteCarlo' => $monteCarlo->map(
                static fn (MonteCarloSimulationResult $analysis): array => $analysis->toArray(),
            )->getOrNull(),
        ];
    }

    /**
     * Drawdown statistics use realized equity after each exit fill and include
     * only observations below the running all-time high for average and median.
     *
     * @return array{
     *     profitFactor: ?float,
     *     closedTradeCount: int,
     *     averageDrawdownPercent: float,
     *     maximumDrawdownPercent: float,
     *     medianDrawdownPercent: float
     * }
     */
    private function performanceMetrics(BacktestAnalysisInput $input): array
    {
        $trades = [];
        $movements = [];
        foreach ($input->orders->enumerate() as [$orderIndex, $order]) {
            $trades[] = [
                'profit_loss' => $order->profitLoss->getOrElse(0.0),
                'has_profit_loss' => $order->profitLoss->isSome(),
                'is_closed' => $order->closeDate->isSome(),
                'portfolio_entry_rejected' => $order->portfolioEntryRejected,
            ];
            if ($order->exitFills->isNotEmpty()) {
                foreach ($order->exitFills->enumerate() as [$fillIndex, $fill]) {
                    if ($fill->capitalAfter->isNone()) {
                        continue;
                    }
                    $movements[] = [
                        'timestamp_micros' => $this->timestampMicros($fill->date->instant),
                        'order_index' => $orderIndex,
                        'fill_index' => $fillIndex,
                        'capital_after' => $fill->capitalAfter->getOrElse(0.0),
                        'portfolio_entry_rejected' => $order->portfolioEntryRejected,
                    ];
                }

                continue;
            }
            if ($order->closeDate->isSome() && $order->capitalAfterClose->isSome()) {
                $closeDate = $order->closeDate->getOrElseThrow(
                    new \LogicException('A closed order must have a closing date.'),
                );
                $movements[] = [
                    'timestamp_micros' => $this->timestampMicros($closeDate->instant),
                    'order_index' => $orderIndex,
                    'fill_index' => 0,
                    'capital_after' => $order->capitalAfterClose->getOrElse(0.0),
                    'portfolio_entry_rejected' => $order->portfolioEntryRejected,
                ];
            }
        }

        return $this->native->evaluate('performance_metrics', [
            'initial_capital' => $input->initialCapital,
            'trades' => $trades,
            'movements' => $movements,
        ]);
    }

    private function timestampMicros(\DateTimeImmutable $timestamp): int
    {
        return (int) $timestamp->format('U') * 1_000_000 + (int) $timestamp->format('u');
    }

    private function runMonteCarloAnalysis(
        Vec $orders,
        MonteCarloSimulationConfig $config,
        ?array $persistedSource,
    ): MonteCarloSimulationResult {
        if ($persistedSource !== null) {
            try {
                if ($persistedSource['pairRunId'] === null) {
                    return $this->runMonteCarlo->executePersistedOverall(
                        $persistedSource['runId'],
                        $persistedSource['configuration'] ?? [],
                        $persistedSource['marketTypeName'] ?? '',
                        $config,
                    );
                }

                return $this->runMonteCarlo->executePersistedPair(
                    $persistedSource['runId'],
                    $persistedSource['pairRunId'],
                    $config,
                );
            } catch (NoPersistedEvaluationResults $exception) {
                throw new NotFoundHttpException('Persisted evaluation results were not found.', $exception);
            } catch (NoClosedEvaluationTrades $exception) {
                throw ValidationException::withMessages(['monte_carlo' => $exception->getMessage()]);
            } catch (InvalidPersistedEvaluationTrade $exception) {
                throw ValidationException::withMessages(['monte_carlo' => $exception->getMessage()]);
            } catch (InvalidPersistedMonteCarloConfiguration $exception) {
                throw ValidationException::withMessages(['trades_per_simulation' => $exception->getMessage()]);
            } catch (EvaluationWorkloadLimitExceeded $exception) {
                throw ValidationException::withMessages(['simulation_count' => $exception->getMessage()]);
            }
        }

        $closedTrades = $orders
            ->filter(static fn (BacktestAnalysisOrder $order): bool => $order->closeDate->isSome());
        if ($closedTrades->isEmpty()) {
            throw ValidationException::withMessages([
                'monte_carlo' => 'Monte Carlo requires at least one closed trade with a numeric P/L.',
            ]);
        }
        if ($closedTrades->exists(
            static fn (BacktestAnalysisOrder $order): bool => $order->profitLoss->isNone(),
        )) {
            throw ValidationException::withMessages([
                'monte_carlo' => 'Every closed trade must have a numeric P/L for Monte Carlo simulation.',
            ]);
        }
        if ($config->riskModel === MonteCarloSimulationConfig::RISK_MODEL_COMPOUNDED_RETURN
            && $closedTrades->exists(
                static function (BacktestAnalysisOrder $order): bool {
                    $capitalAtOpen = $order->capitalAtOpen->getOrNull();

                    return $capitalAtOpen === null || $capitalAtOpen <= 0 || ! is_finite($capitalAtOpen);
                },
            )) {
            throw ValidationException::withMessages([
                'monte_carlo' => 'Compounded return requires a positive opening capital for every closed trade.',
            ]);
        }
        if ($config->method === MonteCarloSimulationConfig::METHOD_SHUFFLE
            && $config->tradesPerSimulation !== null
            && $config->tradesPerSimulation !== $closedTrades->count()) {
            throw ValidationException::withMessages([
                'trades_per_simulation' => 'Shuffle must use every historical closed trade exactly once.',
            ]);
        }

        $trades = $closedTrades->map(
            static fn (BacktestAnalysisOrder $order): MonteCarloTrade => new MonteCarloTrade(
                profitLoss: $order->profitLoss->getOrElse(0.0),
                capitalAtOpen: $order->capitalAtOpen,
            ),
        );

        return $this->runMonteCarlo->execute($trades, $config);
    }

    /**
     * @param  array<string, mixed>  $result
     * @return Vec<BacktestAnalysisOrder>
     */
    private function sessionOrders(array $result): Vec
    {
        $orders = $result['order_history'] ?? null;
        if (! is_array($orders) || ! array_is_list($orders)) {
            throw new \UnexpectedValueException('Backtest result requires an order-history list.');
        }

        return Vec::fromArray($orders)->map(
            static function (mixed $order): BacktestAnalysisOrder {
                if (! is_array($order)) {
                    throw new \UnexpectedValueException('Every backtest order must be a record.');
                }

                return BacktestAnalysisOrder::fromArray($order);
            },
        );
    }
}
