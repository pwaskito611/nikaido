<?php

declare(strict_types=1);

namespace App\Feature\Evaluation\Action;

use App\Platform\Native\EvaluationWorkloadLimitExceeded;
use App\Platform\Native\NativeEngine;
use App\Platform\Native\NoPersistedEvaluationResults;
use Symfony\Component\HttpKernel\Exception\HttpException;
use Symfony\Component\HttpKernel\Exception\NotFoundHttpException;

class LoadMarketTypePairEvaluationAction
{
    public function __construct(
        private readonly NativeEngine $native,
    ) {}

    /**
     * @return array{
     *     result: array<string, mixed>,
     *     performanceMetrics: array{profitFactor: ?float, closedTradeCount: int, averageDrawdownPercent: float, maximumDrawdownPercent: float, medianDrawdownPercent: float},
     *     evaluationPage: array<string, mixed>,
     *     persistedSource: array{runId: int, pairRunId: int}
     * }
     */
    public function execute(
        int $runId,
        int $pairRunId,
        int $page = 1,
        ?int $clusterCount = null,
        int $selectedCluster = 1,
    ): array {
        try {
            $evaluationPage = $this->native->evaluate('evaluation_page', [
                'run_id' => $runId,
                'pair_run_id' => $pairRunId,
                'page' => $page,
                'page_size' => 10,
                'cluster_count' => $clusterCount ?? 0,
                'selected_cluster' => $clusterCount === null ? 1 : $selectedCluster,
                'configuration_json' => '{}',
                'market_type_name' => '',
            ]);
        } catch (NoPersistedEvaluationResults) {
            throw new NotFoundHttpException;
        } catch (EvaluationWorkloadLimitExceeded $exception) {
            throw new HttpException(413, $exception->getMessage(), $exception);
        }

        return [
            'result' => $evaluationPage['result'],
            'performanceMetrics' => $evaluationPage['performance_metrics'],
            'evaluationPage' => $evaluationPage,
            'persistedSource' => ['runId' => $runId, 'pairRunId' => $pairRunId],
        ];
    }
}
