<?php

declare(strict_types=1);

namespace App\Feature\Evaluation\Action;

use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisDecision;
use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisOrder;
use App\Feature\Evaluation\Request\BacktestResultsRequest;
use Illuminate\Pagination\LengthAwarePaginator;

class PrepareBacktestEvaluationPageAction
{
    public function __construct(
        private readonly AnalyzeBacktestResultsAction $analyze,
    ) {}

    /**
     * @param  array<string, mixed>  $result
     * @return array<string, mixed>
     */
    public function execute(
        BacktestResultsRequest $request,
        array $result,
        string $analysisAction,
        string $resultsTitle,
        string $resultsEyebrow,
        string $returnUrl,
        ?int $successfulPairCount = null,
        ?array $performanceMetrics = null,
        ?array $persistedSource = null,
        ?array $persistedPage = null,
    ): array {
        if ($persistedPage !== null) {
            return $this->prepareNativePage(
                $request,
                $persistedPage,
                $analysisAction,
                $resultsTitle,
                $resultsEyebrow,
                $returnUrl,
                $successfulPairCount,
                $persistedSource,
            );
        }

        if ($persistedSource !== null) {
            throw new \LogicException('Persisted evaluation results require a native evaluation page.');
        }

        $options = $request->toAnalysisOptions();

        return $this->prepareNativePage(
            $request,
            $this->analyze->executeSessionEvaluationPage($request, $result),
            $analysisAction,
            $resultsTitle,
            $resultsEyebrow,
            $returnUrl,
            $successfulPairCount,
            null,
            $this->analyze->executeSessionOptionalAnalyses($options, $result),
        );
    }

    /**
     * The native page operation returns bounded raw records; PHP only adapts
     * those records for presentation.
     *
     * @param  array<string, mixed>  $page
     * @return array<string, mixed>
     */
    private function prepareNativePage(
        BacktestResultsRequest $request,
        array $page,
        string $analysisAction,
        string $resultsTitle,
        string $resultsEyebrow,
        string $returnUrl,
        ?int $successfulPairCount,
        ?array $persistedSource,
        ?array $providedOptionalAnalyses = null,
    ): array {
        $persistedEvaluationResult = $page['persisted_analysis_result'] ?? $page['result'];
        unset($page['persisted_analysis_result']);
        $optionalAnalyses = $providedOptionalAnalyses
            ?? ($persistedSource === null
                ? ['stressTest' => null, 'spreadStressTest' => null, 'monteCarlo' => null]
                : $this->analyze->executePersistedOptionalAnalyses(
                    $request->toAnalysisOptions(),
                    $persistedSource,
                    $persistedEvaluationResult,
                ));
        $result = $page['result'];
        $rawOrders = $page['orders']['data'];
        $rawDecisions = $page['decisions']['data'];
        $orders = array_map(
            static fn (array $order): array => BacktestAnalysisOrder::fromArray($order)->toPresentationArray(),
            $rawOrders,
        );
        $decisions = array_map(
            static fn (array $decision): array => BacktestAnalysisDecision::fromArray(
                $decision,
                is_string($result['pair'] ?? null) ? $result['pair'] : null,
            )->toPresentationArray(),
            $rawDecisions,
        );
        $pagePaginator = fn (array $pageData, array $items): LengthAwarePaginator => new LengthAwarePaginator(
            $items,
            (int) $pageData['total'],
            (int) $pageData['per_page'],
            (int) $pageData['current_page'],
            ['path' => $request->url(), 'query' => $request->query()],
        );
        $executionConfig = $result['execution_config'] ?? null;
        $tradeCostConfig = is_array($executionConfig)
            ? ($executionConfig['trade_costs'] ?? ['enabled' => false, 'components' => []])
            : ['enabled' => false, 'components' => []];
        $modeledCostLabels = [];
        foreach ($tradeCostConfig['components'] ?? [] as $component => $configuration) {
            if (($tradeCostConfig['enabled'] ?? false) && ($configuration['enabled'] ?? false)) {
                $modeledCostLabels[] = str_replace('_', ' ', (string) $component);
            }
        }
        $metrics = $page['performance_metrics'];
        $clusterCount = $page['cluster_count'];
        $orderPaginator = $pagePaginator($page['orders'], $orders);

        return [
            'backtest' => $result,
            'evaluatedCandleCount' => (int) $page['evaluated_candle_count'],
            'cashFlowCount' => (int) $page['cash_flow_count'],
            'executionConfig' => $executionConfig,
            'tradeCostConfig' => $tradeCostConfig,
            'openedOrderCount' => (int) $page['opened_order_count'],
            'rejectedOrders' => $page['rejected_orders']['data'],
            'rejectedOrderCount' => (int) $page['rejected_orders']['total'],
            'rejectedOrderPaginator' => $pagePaginator(
                $page['rejected_orders'],
                $page['rejected_orders']['data'],
            ),
            'engineRejectedOrderCount' => (int) $page['engine_rejected_order_count'],
            'sharedRejectedOrderCount' => (int) $page['shared_rejected_order_count'],
            'closedOrderCount' => (int) $page['closed_order_count'],
            'tradeCostTotals' => $page['trade_cost_totals'],
            'totalAdditionalTradeCosts' => (float) $page['total_additional_trade_costs'],
            'modeledCostLabels' => implode(', ', $modeledCostLabels),
            'orders' => $orders,
            'orderPaginator' => $orderPaginator,
            'decisions' => $pagePaginator($page['decisions'], $decisions),
            'clusterCount' => $clusterCount,
            'selectedCluster' => $page['selected_cluster'],
            'clusterOptions' => $clusterCount === null ? [] : range(1, $clusterCount),
            'clusterAnalysis' => $page['cluster_analysis'],
            'capitalChart' => $page['capital_chart'],
            'profitFactor' => $metrics['profitFactor'] ?? null,
            'closedTradeCount' => (int) ($metrics['closedTradeCount'] ?? 0),
            'averageDrawdownPercent' => (float) ($metrics['averageDrawdownPercent'] ?? 0.0),
            'maximumDrawdownPercent' => (float) ($metrics['maximumDrawdownPercent'] ?? 0.0),
            'medianDrawdownPercent' => (float) ($metrics['medianDrawdownPercent'] ?? 0.0),
            'stressTest' => $optionalAnalyses['stressTest'],
            'spreadStressTest' => $optionalAnalyses['spreadStressTest'],
            'monteCarlo' => $optionalAnalyses['monteCarlo'],
            'analysisAction' => $analysisAction,
            'resultsTitle' => $resultsTitle,
            'resultsEyebrow' => $resultsEyebrow,
            'returnUrl' => $returnUrl,
            'successfulPairCount' => $successfulPairCount,
        ];
    }
}
