<?php

declare(strict_types=1);

namespace App\Feature\Evaluation\Action;

use App\Feature\Backtest\Action\MarketTypeBacktests\LoadMarketTypeOverallResultAction;
use App\Platform\Native\EvaluationWorkloadLimitExceeded;
use App\Platform\Native\NativeEngine;
use App\Platform\Native\NoPersistedEvaluationResults;
use Symfony\Component\HttpKernel\Exception\HttpException;

class LoadMarketTypeOverallEvaluationAction
{
    public function __construct(
        private readonly LoadMarketTypeOverallResultAction $loadOverallResult,
        private readonly NativeEngine $native,
    ) {}

    /**
     * @return array{result: array<string, mixed>, successfulPairCount: int, performanceMetrics: array{profitFactor: ?float, closedTradeCount: int, averageDrawdownPercent: float, maximumDrawdownPercent: float, medianDrawdownPercent: float}, evaluationPage: array<string, mixed>, persistedSource: array{runId: int, pairRunId: null, configuration: array<string, mixed>, marketTypeName: string}}
     */
    public function execute(
        int $runId,
        int $page = 1,
        ?int $clusterCount = null,
        int $selectedCluster = 1,
    ): array {
        $overall = $this->loadOverallResult->execute($runId);
        try {
            $evaluationPage = $this->native->evaluate('evaluation_page', [
                'run_id' => $runId,
                'pair_run_id' => 0,
                'page' => $page,
                'page_size' => 10,
                'cluster_count' => $clusterCount ?? 0,
                'selected_cluster' => $clusterCount === null ? 1 : $selectedCluster,
                'configuration_json' => json_encode(
                    $overall['run']->configuration,
                    JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION,
                ),
                'market_type_name' => $overall['run']->market_type_name,
            ]);
        } catch (NoPersistedEvaluationResults) {
            throw new HttpException(409);
        } catch (EvaluationWorkloadLimitExceeded $exception) {
            throw new HttpException(413, $exception->getMessage(), $exception);
        }

        return [
            'result' => $evaluationPage['result'],
            'successfulPairCount' => $evaluationPage['successful_pair_count'],
            'performanceMetrics' => $evaluationPage['performance_metrics'],
            'evaluationPage' => $evaluationPage,
            'persistedSource' => [
                'runId' => $runId,
                'pairRunId' => null,
                'configuration' => $overall['run']->configuration,
                'marketTypeName' => $overall['run']->market_type_name,
            ],
        ];
    }
}
