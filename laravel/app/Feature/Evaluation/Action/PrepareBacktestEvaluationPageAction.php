<?php

declare(strict_types=1);

namespace App\Feature\Evaluation\Action;

use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisDecision;
use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisInput;
use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisOrder;
use App\Feature\Evaluation\Data\BacktestResultsAnalysis;
use App\Feature\Evaluation\Data\FluctuationStressTestResult;
use App\Feature\Evaluation\Data\MonteCarloSimulationResult;
use App\Feature\Evaluation\Data\SpreadStressTestResult;
use App\Feature\Evaluation\Request\BacktestResultsRequest;
use Exact\Collection\Map;
use Exact\Collection\Vec;
use Exact\Query\Query;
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
            return $this->preparePersistedPage(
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

        $options = $request->toAnalysisOptions();
        $analysis = $this->analyze->execute(
            BacktestAnalysisInput::fromPersistedResult(
                $result,
                $persistedSource === null && $options->stressParameter->isSome(),
            ),
            $options,
            $performanceMetrics,
            $persistedSource,
        );
        $clusterCount = $analysis->clusterCount->getOrNull();
        $orderHistory = Vec::fromArray($result['order_history']);
        $tradeCostTotals = Query::from($orderHistory)
            ->flatMap(
                static fn (array $order): Vec => Vec::fromArray(
                    Map::fromArray($order['trade_costs'] ?? [])->entries(),
                )->map(static fn (array $entry): array => [$entry[0], (float) $entry[1]]),
            )
            ->groupFold(
                static fn (array $entry): string => $entry[0],
                0.0,
                static fn (float $total, array $entry): float => $total + $entry[1],
            );
        $tradeCostConfiguration = $result['execution_config']['trade_costs'] ?? ['enabled' => false, 'components' => []];
        $modeledCostLabels = Vec::fromArray(Map::fromArray($tradeCostConfiguration['components'] ?? [])
            ->filter(
                static fn (array $component): bool => $tradeCostConfiguration['enabled']
                    && ($component['enabled'] ?? false),
            )
            ->keys()
        )
            ->map(static fn (string $component): string => str_replace('_', ' ', $component))
            ->toArray();
        $rejectedOrders = $this->rejectedOrders($result);

        return [
            'backtest' => $result,
            'evaluatedCandleCount' => $this->evaluatedCandleCount($result),
            'executionConfig' => $result['execution_config'] ?? null,
            'tradeCostConfig' => $tradeCostConfiguration,
            'openedOrderCount' => $orderHistory
                ->filter(static fn (array $order): bool => empty($order['portfolio_entry_rejected']))
                ->count(),
            'rejectedOrders' => $rejectedOrders,
            'engineRejectedOrderCount' => count(array_filter(
                $rejectedOrders,
                static fn (array $order): bool => $order['source'] === 'engine',
            )),
            'sharedRejectedOrderCount' => count(array_filter(
                $rejectedOrders,
                static fn (array $order): bool => $order['source'] === 'shared_portfolio',
            )),
            'closedOrderCount' => $orderHistory
                ->filter(static fn (array $order): bool => ($order['close_date'] ?? null) !== null)
                ->count(),
            'tradeCostTotals' => $tradeCostTotals->toArray(),
            'totalAdditionalTradeCosts' => Vec::fromArray($tradeCostTotals->values())
                ->foldLeft(0.0, static fn (float $total, float $amount): float => $total + $amount),
            'modeledCostLabels' => implode(', ', $modeledCostLabels),
            'orders' => $analysis->orders
                ->filter(static fn (BacktestAnalysisOrder $order): bool => ! $order->portfolioEntryRejected)
                ->map(static fn (BacktestAnalysisOrder $order): array => $order->toPresentationArray())
                ->toArray(),
            'decisions' => $this->paginateDecisions($request, $analysis),
            'clusterCount' => $clusterCount,
            'selectedCluster' => $analysis->selectedCluster->getOrNull(),
            'clusterOptions' => $clusterCount === null ? [] : range(1, $clusterCount),
            'clusterAnalysis' => $analysis->clusterAnalysis->toArray(),
            'capitalChart' => $analysis->capitalChart->toArray(),
            'profitFactor' => $analysis->profitFactor,
            'closedTradeCount' => $analysis->closedTradeCount,
            'averageDrawdownPercent' => $analysis->averageDrawdownPercent,
            'maximumDrawdownPercent' => $analysis->maximumDrawdownPercent,
            'medianDrawdownPercent' => $analysis->medianDrawdownPercent,
            'stressTest' => $analysis->stressTest->map(
                static fn (FluctuationStressTestResult $stressTest): array => $stressTest->toArray(),
            )->getOrNull(),
            'spreadStressTest' => $analysis->spreadStressTest->map(
                static fn (SpreadStressTestResult $spreadStressTest): array => $spreadStressTest->toArray(),
            )->getOrNull(),
            'monteCarlo' => $analysis->monteCarlo->map(
                static fn (MonteCarloSimulationResult $monteCarlo): array => $monteCarlo->toArray(),
            )->getOrNull(),
            'analysisAction' => $analysisAction,
            'resultsTitle' => $resultsTitle,
            'resultsEyebrow' => $resultsEyebrow,
            'returnUrl' => $returnUrl,
            'successfulPairCount' => $successfulPairCount,
            'cashFlowCount' => count($result['cash_flows'] ?? []),
            'rejectedOrderCount' => count($rejectedOrders),
        ];
    }

    /**
     * The native page operation owns persisted-history scans and returns
     * bounded raw records; PHP only adapts those records for presentation.
     *
     * @param  array<string, mixed>  $page
     * @return array<string, mixed>
     */
    private function preparePersistedPage(
        BacktestResultsRequest $request,
        array $page,
        string $analysisAction,
        string $resultsTitle,
        string $resultsEyebrow,
        string $returnUrl,
        ?int $successfulPairCount,
        ?array $persistedSource,
    ): array {
        $optionalAnalyses = $persistedSource === null
            ? ['stressTest' => null, 'spreadStressTest' => null, 'monteCarlo' => null]
            : $this->analyze->executePersistedOptionalAnalyses(
                $request->toAnalysisOptions(),
                $persistedSource,
            );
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

    /**
     * @param  array<string, mixed>  $result
     * @return list<array{pair: ?string, order_id: int|string|null, date: ?string, signal: string, quantity: int|float|string|null, quantity_unit: string, reason: string, source: string}>
     */
    private function rejectedOrders(array $result): array
    {
        $rejectedOrders = [];
        foreach ($result['order_history'] ?? [] as $order) {
            if (! is_array($order) || empty($order['portfolio_entry_rejected'])) {
                continue;
            }

            $rejectedOrders[] = [
                'pair' => is_string($order['pair'] ?? $result['pair'] ?? null)
                    ? ($order['pair'] ?? $result['pair'])
                    : null,
                'order_id' => is_int($order['id'] ?? null) || is_string($order['id'] ?? null)
                    ? $order['id']
                    : null,
                'date' => is_string($order['open_date'] ?? null) ? $order['open_date'] : null,
                'signal' => is_string($order['signal'] ?? null) ? $order['signal'] : 'unknown',
                'quantity' => is_int($order['requested_position_size'] ?? null)
                    || is_float($order['requested_position_size'] ?? null)
                    || is_string($order['requested_position_size'] ?? null)
                    ? $order['requested_position_size']
                    : null,
                'quantity_unit' => is_string($order['quantity_unit'] ?? null) ? $order['quantity_unit'] : 'units',
                'reason' => is_string($order['portfolio_rejection_reason'] ?? null)
                    ? $order['portfolio_rejection_reason']
                    : (is_string($order['close_reason'] ?? null) ? $order['close_reason'] : 'shared_capital_rejected'),
                'source' => 'shared_portfolio',
            ];
        }

        foreach ($result['results'] ?? [] as $decision) {
            if (! is_array($decision) || ($decision['entry_order_status'] ?? null) !== 'rejected') {
                continue;
            }
            $candle = is_array($decision['candle'] ?? null) ? $decision['candle'] : [];
            $date = $candle['price_date'] ?? null;
            if ($date instanceof \DateTimeInterface) {
                $date = $date->format('Y-m-d H:i:s');
            }

            $rejectedOrders[] = [
                'pair' => is_string($decision['pair'] ?? $result['pair'] ?? null)
                    ? ($decision['pair'] ?? $result['pair'])
                    : null,
                'order_id' => null,
                'date' => is_string($date) ? $date : null,
                'signal' => is_string($decision['signal'] ?? null) ? $decision['signal'] : 'unknown',
                'quantity' => is_int($decision['quantity'] ?? null)
                    || is_float($decision['quantity'] ?? null)
                    || is_string($decision['quantity'] ?? null)
                    ? $decision['quantity']
                    : null,
                'quantity_unit' => is_string($decision['quantity_unit'] ?? null) ? $decision['quantity_unit'] : 'units',
                'reason' => is_string($decision['entry_rejection_reason'] ?? null)
                    ? $decision['entry_rejection_reason']
                    : 'engine_rejected',
                'source' => 'engine',
            ];
        }

        usort($rejectedOrders, static fn (array $left, array $right): int => [
            $left['date'] ?? '',
            $left['pair'] ?? '',
            $left['source'],
        ] <=> [
            $right['date'] ?? '',
            $right['pair'] ?? '',
            $right['source'],
        ]);

        return $rejectedOrders;
    }

    /**
     * @param  array<string, mixed>  $result
     */
    private function evaluatedCandleCount(array $result): int
    {
        $evaluatedCandles = [];
        foreach ($result['results'] ?? [] as $index => $decision) {
            $candle = is_array($decision) ? ($decision['candle'] ?? null) : null;
            $timestamp = is_array($candle) ? ($candle['price_date'] ?? null) : null;
            if ($timestamp instanceof \DateTimeInterface) {
                $timestamp = $timestamp->format('Y-m-d H:i:s.u');
            }

            $pair = is_array($decision) && is_string($decision['pair'] ?? null)
                ? $decision['pair']
                : (is_string($result['pair'] ?? null) ? $result['pair'] : '');
            $candleKey = is_string($timestamp)
                ? $timestamp
                : 'decision-'.$index;
            $evaluatedCandles[$pair."\0".$candleKey] = true;
        }

        return count($evaluatedCandles);
    }

    private function paginateDecisions(
        BacktestResultsRequest $request,
        BacktestResultsAnalysis $analysis,
    ): LengthAwarePaginator {
        $page = (int) ($request->validated('page') ?? 1);
        $decisions = $analysis->decisions
            ->map(static fn (BacktestAnalysisDecision $decision): array => $decision->toPresentationArray())
            ->toArray();

        return new LengthAwarePaginator(
            array_slice($decisions, ($page - 1) * 50, 50),
            count($decisions),
            50,
            $page,
            ['path' => $request->url(), 'query' => $request->query()],
        );
    }
}
