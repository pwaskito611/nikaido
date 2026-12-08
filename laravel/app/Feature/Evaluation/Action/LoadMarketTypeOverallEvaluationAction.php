<?php

declare(strict_types=1);

namespace App\Feature\Evaluation\Action;

use App\Feature\Backtest\Action\MarketTypeBacktests\LoadMarketTypeOverallResultAction;
use App\Feature\Evaluation\Repository\NormalizedOverallEvaluationPageRepository;
use App\Platform\Native\EvaluationWorkloadLimitExceeded;
use App\Platform\Native\NativeEngine;
use App\Platform\Native\NoPersistedEvaluationResults;
use Symfony\Component\HttpKernel\Exception\HttpException;

class LoadMarketTypeOverallEvaluationAction
{
    public function __construct(
        private readonly LoadMarketTypeOverallResultAction $loadOverallResult,
        private readonly NormalizedOverallEvaluationPageRepository $normalizedPage,
        private readonly NativeEngine $native,
    ) {}

    /**
     * @return array{result: array<string, mixed>, successfulPairCount: int, performanceMetrics: array{profitFactor: ?float, closedTradeCount: int, averageDrawdownPercent: float, maximumDrawdownPercent: float, medianDrawdownPercent: float}, evaluationPage: array<string, mixed>, persistedSource: array{runId: int, pairRunId: null, configuration: array<string, mixed>, marketTypeName: string}}
     */
    public function execute(
        int $runId,
        int $page = 1,
    ): array {
        $overall = $this->loadOverallResult->execute($runId);

        try {
            $combined = $this->native->evaluate('persisted_overall_evaluation', [
                'run_id' => $runId,
                'configuration_json' => json_encode(
                    $overall['run']->configuration,
                    JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION,
                ),
                'market_type_name' => $overall['run']->market_type_name,
                'include_decisions' => false,
            ]);
            $evaluationPage = $this->native->evaluate('session_evaluation_page', [
                'result_json' => json_encode(
                    $combined['result'],
                    JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION,
                ),
                'page' => $page,
                'page_size' => 10,
                'cluster_count' => 0,
                'selected_cluster' => 1,
            ]);
            $evaluationPage['successful_pair_count'] = $combined['successful_pair_count'];
            $evaluationPage['persisted_analysis_result'] = $combined['result'];
            $evaluationPage['orders'] = $this->normalizedPage->orders($runId, $page, 10);
            $evaluationPage['decisions'] = $this->normalizedPage->decisions($runId, $page, 10);
            $evaluationPage['rejected_orders'] = $this->normalizedPage->rejectedOrders($runId, $page, 10);
            $evaluationPage['order_count'] = $evaluationPage['orders']['total'];
            $evaluationPage['evaluated_candle_count'] = $this->normalizedPage->evaluatedCandleCount($runId);
            $evaluationPage['engine_rejected_order_count'] = $this->normalizedPage->engineRejectedOrderCount($runId);
            $evaluationPage['shared_rejected_order_count'] = $this->normalizedPage->sharedRejectedOrderCount($runId);
        } catch (NoPersistedEvaluationResults) {
            throw new HttpException(409);
        } catch (EvaluationWorkloadLimitExceeded $exception) {
            throw new HttpException(413, $exception->getMessage(), $exception);
        }

        return [
            'result' => $evaluationPage['result'],
            'successfulPairCount' => $combined['successful_pair_count'],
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
