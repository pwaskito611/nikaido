<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Process;

use App\Feature\Backtest\Config\PartialFillMode;
use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\Backtest\Config\UnfilledOrderPolicy;
use App\Feature\Backtest\Data\BacktestDecision;
use App\Feature\Backtest\Data\BacktestEntryFill;
use App\Feature\Backtest\Data\BacktestExecutionConfiguration;
use App\Feature\Backtest\Data\BacktestExitFill;
use App\Feature\Backtest\Data\BacktestOrderHistoryEntry;
use App\Feature\Backtest\Data\BacktestPriceObservation;
use App\Feature\Backtest\Data\IntrabarSimulationEvent;
use App\Feature\Backtest\Data\SpecificPairBacktestResult;
use App\Feature\Backtest\Data\StressTestPriceSource;
use App\Feature\Backtest\Data\StressTestTimestamp;
use App\Feature\Backtest\Execution\PartialFill;
use App\Feature\Backtest\Execution\SlippageCalculator;
use App\Feature\MarketPairs\Data\CfdContractSpecification;
use App\Feature\MarketPairs\Data\MarketPairMarketData;
use App\Feature\MarketPrice\Model\MarketPrice;
use App\Platform\Native\NativeKernel;
use App\Platform\Strategy\Strategy;
use ArrayIterator;
use Exact\Collection\Vec;
use Exact\Type\Option\Option;
use Exact\Type\Tuple\Pair;
use Gauss\Number\Number;
use Generator;
use Iterator;
use IteratorIterator;
use LogicException;
use Nikaido\Strategy\Enums\IntrabarPhase;
use Nikaido\Strategy\Enums\StrategySignal;
use Nikaido\Strategy\Models\CashFlowDataCollection;
use Nikaido\Strategy\Models\FundamentalDataCollection;
use Nikaido\Strategy\Models\NewsDataCollection;
use Nikaido\Strategy\Models\RelatedMarketPairData;
use Nikaido\Strategy\Models\StrategyDecision;
use Nikaido\Strategy\Models\StrategyExecutionContext;
use Nikaido\Strategy\Models\StrategyMarketEvent;
use Traversable;
use UnexpectedValueException;

class SpecificPairBacktestProcess
{
    private readonly PartialFill $partialFill;

    private readonly TradeCostCalculator $tradeCostCalculator;

    private readonly BuildIntrabarSimulationEventsProcess $buildIntrabarEvents;

    private readonly NativeKernel $native;

    public function __construct(
        private readonly Strategy $strategy,
        ?BuildIntrabarSimulationEventsProcess $buildIntrabarEvents = null,
        ?NativeKernel $native = null,
    ) {
        $this->native = $native ?? new NativeKernel;
        $this->partialFill = new PartialFill($this->native);
        $this->tradeCostCalculator = new TradeCostCalculator($this->native);
        $this->buildIntrabarEvents = $buildIntrabarEvents ?? new BuildIntrabarSimulationEventsProcess($this->native);
    }

    public function usesOneShotNativeRuntime(): bool
    {
        return get_class($this->strategy) === Strategy::class;
    }

    public function execute(
        SpecificPairTestConfig $config,
        MarketPairMarketData $marketData,
        FundamentalDataCollection $fundamentals,
        ?CashFlowDataCollection $cashFlows = null,
        ?NewsDataCollection $news = null,
    ): SpecificPairBacktestResult {
        $cashFlows ??= new CashFlowDataCollection;
        $news ??= new NewsDataCollection;
        $quantityUnit = $marketData->quantityUnit->value;
        $configuredQuantityMultiplier = $marketData->contractSize;
        $contractSpecification = $marketData->contractSpecification
            ?? throw new UnexpectedValueException('Complete the CFD contract profile before running a backtest.');
        $quantityMultiplier = $quantityUnit === 'units' ? 1.0 : (float) $configuredQuantityMultiplier;
        $candles = $marketData->candles;
        if ($this->usesOneShotNativeRuntime()) {
            return $this->mapNativeResult(
                $this->native->runBacktest($candles, $config, $marketData, $cashFlows),
                $config,
                $marketData,
                $quantityUnit,
                $configuredQuantityMultiplier,
                $cashFlows,
            );
        }

        $relatedMarketPairs = [];
        foreach ($marketData->relatedMarketPairs as $relatedPair) {
            $relatedMarketPairs[$relatedPair->marketPairId] = new RelatedMarketPairData(
                $relatedPair->marketPairId,
                $relatedPair->base,
                $relatedPair->quote,
                $relatedPair->timeframeTypeId,
                $relatedPair->candles,
            );
        }
        $context = new StrategyExecutionContext(
            $config->initialCapital,
            $quantityUnit,
            $quantityMultiplier,
            $marketData->marketPairId,
            $marketData->base !== null && $marketData->quote !== null
                ? $marketData->base.'/'.$marketData->quote
                : null,
            $relatedMarketPairs,
            $config->timeframeTypeId,
            $fundamentals,
            $cashFlows,
            $contractSpecification->pnlPerPriceUnit(),
            $news,
        );
        $decisions = $this->strategy->execute(
            $this->strategyEvents($this->buildIntrabarEvents->execute($candles)),
            $context,
        );
        $events = $this->buildIntrabarEvents->execute($candles);
        $decisions = $this->normalizeLegacyCandleDecisions($decisions, $candles->count());

        return $this->simulate(
            $events,
            $decisions,
            $config,
            $quantityUnit,
            $configuredQuantityMultiplier,
            $contractSpecification,
            $context,
            $cashFlows,
            $candles->count() * count(IntrabarPhase::cases()),
        );
    }

    /**
     * @param  array{
     *     decisions: list<array<string, int|float|string|null>>,
     *     orders: list<array<string, int|float|string|null|array<int, float>>>,
     *     fills: list<array<string, int|float|string|null|array<int, float>>>,
     *     cashFlows: list<array<string, int|float>>,
     *     summary: array<string, int|float>
     * }  $nativeResult
     */
    private function mapNativeResult(
        array $nativeResult,
        SpecificPairTestConfig $config,
        MarketPairMarketData $marketData,
        string $quantityUnit,
        string $configuredQuantityMultiplier,
        CashFlowDataCollection $cashFlows,
    ): SpecificPairBacktestResult {
        $expectedEventCount = $marketData->candles->count() * count(IntrabarPhase::cases());
        if (count($nativeResult['decisions']) !== $expectedEventCount) {
            throw new UnexpectedValueException('The native backtest returned an incomplete intrabar decision stream.');
        }

        $decisions = [];
        $phases = IntrabarPhase::cases();
        foreach ($nativeResult['decisions'] as $index => $row) {
            $candleIndex = intdiv($index, count($phases));
            $source = $marketData->candles->at($candleIndex);
            if ($source->price_date < $config->from || $row['is_active'] !== 1) {
                continue;
            }
            if (! isset($phases[$row['phase']])) {
                throw new UnexpectedValueException('The native backtest returned an unsupported intrabar phase.');
            }

            $phase = $phases[$row['phase']];
            $attributes = array_replace($source->getAttributes(), [
                'open' => $row['mid'],
                'high' => $row['mid'],
                'low' => $row['mid'],
                'close' => $row['mid'],
                'mid_low' => $row['mid'],
                'midpoint' => $row['mid'],
                'mid_high' => $row['mid'],
                'source_high' => $row['source_high'],
                'source_low' => $row['source_low'],
                'bid_open' => $row['bid'],
                'bid_high' => $row['bid'],
                'bid_low' => $row['bid'],
                'bid_close' => $row['bid'],
                'bid_mid_low' => $row['bid'],
                'bid_midpoint' => $row['bid'],
                'bid_mid_high' => $row['bid'],
                'ask_open' => $row['ask'],
                'ask_high' => $row['ask'],
                'ask_low' => $row['ask'],
                'ask_close' => $row['ask'],
                'ask_mid_low' => $row['ask'],
                'ask_midpoint' => $row['ask'],
                'ask_mid_high' => $row['ask'],
                'volume' => $row['volume'],
                'intrabar_phase' => $phase->value,
            ]);
            $candle = new MarketPrice;
            $candle->setRawAttributes($attributes, true);

            $signal = $this->runtimeSignal($row['signal']);
            $entryStatus = $this->runtimeEntryStatus($row['entry_status']);
            $rejectionReason = match ($row['rejection_reason']) {
                0 => null,
                1 => 'minimum_quantity',
                2 => 'insufficient_initial_margin',
                default => throw new UnexpectedValueException('The native backtest returned an unsupported entry rejection reason.'),
            };
            $decisions[] = new BacktestDecision(
                candle: $candle,
                entered: $signal !== StrategySignal::None && $entryStatus !== 'rejected',
                signal: $signal,
                quantity: Option::from($row['has_quantity'] === 1
                    ? $row['quantity']
                    : null),
                quantityUnit: $quantityUnit,
                stopLoss: Option::from($row['has_stop_loss'] === 1
                    ? $row['stop_loss']
                    : null),
                takeProfit: Option::from($row['has_take_profit'] === 1
                    ? $row['take_profit']
                    : null),
                entryOrderStatus: $entryStatus,
                entryRejectionReason: $rejectionReason,
            );
        }

        $costNames = [
            'commission', 'exchange_fee', 'clearing_fee', 'regulatory_fee',
            'transaction_tax', 'borrow_fee', 'financing_fee',
        ];
        $fillsByOrder = [];
        foreach ($nativeResult['fills'] as $fill) {
            $fillsByOrder[$fill['order_id']][] = $fill;
        }
        $orders = [];
        foreach ($nativeResult['orders'] as $row) {
            $openDate = $this->nativeTimestamp($row['open_timestamp']);
            $closeDate = $row['close_timestamp'] === ''
                ? null
                : $this->nativeTimestamp($row['close_timestamp']);
            $order = new BacktestOrderHistoryEntry(
                id: $row['id'],
                signal: $this->runtimeSignal($row['signal'])->value,
                openDate: $openDate,
                entryPrice: $row['entry_price'],
                entryPriceSource: $this->runtimePriceSource($row['entry_price_source'])->value,
                stopLoss: $row['stop_loss'],
                takeProfit: $row['take_profit'],
                strategyQuantity: $row['strategy_quantity'],
                quantityUnit: $quantityUnit,
                quantityMultiplier: $row['quantity_multiplier'],
                pnlMultiplier: $row['pnl_multiplier'],
                requestedRiskAmount: $row['requested_risk_amount'],
                positionSize: $row['position_size'],
                requestedPositionSize: $row['requested_position_size'],
                capitalAtOpen: $row['capital_at_open'],
                decisionDate: $openDate,
                requestedInitialMargin: $row['requested_initial_margin'],
            );
            $order->remainingEntryQuantity = $row['remaining_entry_quantity'];
            $order->remainingPositionSize = $row['remaining_position_size'];
            $order->closedPositionSize = $row['closed_position_size'];
            $order->cancelledEntryQuantity = $row['cancelled_entry_quantity'];
            $order->cancelledExitQuantity = $row['cancelled_exit_quantity'];
            $order->riskAmount = $row['risk_amount'];
            $order->grossRealizedProfitLoss = $row['gross_realized_profit_loss'];
            $order->realizedProfitLoss = $row['realized_profit_loss'];
            $order->tradeCostTotals = array_combine($costNames, $row['trade_cost_totals'])
                ?: array_fill_keys($costNames, 0.0);
            $order->closeDate = $closeDate;
            $order->closeReason = $row['close_reason'] === 0
                ? null
                : $this->runtimeExitReason($row['close_reason']);
            $order->closePrice = $row['is_closed'] === 1 ? $row['close_price'] : null;
            $order->profitLoss = $row['is_closed'] === 1 ? $row['profit_loss'] : null;
            $order->capitalAfterClose = $row['is_closed'] === 1 ? $row['capital_after_close'] : null;
            $order->pendingExitReason = $row['pending_exit_reason'] === 0
                ? Option::none()
                : Option::some($this->runtimeExitReason($row['pending_exit_reason']));
            $order->pendingExitRequestedQuantity = $row['pending_exit_reason'] === 0
                ? Option::none()
                : Option::some($row['pending_exit_quantity']);

            $orderFills = $fillsByOrder[$row['id']] ?? [];
            foreach ($orderFills as $fill) {
                $tradeCosts = $this->runtimeTradeCosts($fill['trade_costs'], $costNames);
                $fillDate = $this->nativeTimestamp($fill['timestamp']);
                $source = $this->runtimePriceSource($fill['price_source'])->value;
                $status = $this->runtimeFillStatus($fill['status']);
                if ($fill['kind'] === 0) {
                    $order->entryFills = $order->entryFills->append(new BacktestEntryFill(
                        quantity: $fill['quantity'],
                        price: $fill['price'],
                        date: $fillDate,
                        source: $source,
                        tradeCosts: $tradeCosts,
                        requestedQuantity: $fill['requested_quantity'],
                        remainingQuantity: $fill['remaining_quantity'],
                        fillRatio: $fill['fill_ratio'],
                        status: $status,
                    ));

                    continue;
                }
                if ($fill['kind'] !== 1) {
                    throw new UnexpectedValueException('The native backtest returned an unsupported fill kind.');
                }
                $order->exitFills = $order->exitFills->append(new BacktestExitFill(
                    quantity: $fill['quantity'],
                    price: $fill['price'],
                    date: $fillDate,
                    source: $this->runtimeExitPriceSource($fill['price_source'], $fill['phase']),
                    reason: $this->runtimeExitReason($fill['reason']),
                    profitLoss: $fill['net_profit_loss'],
                    capitalAfter: Option::some($fill['capital_after']),
                    grossProfitLoss: $fill['gross_profit_loss'],
                    tradeCosts: $tradeCosts,
                    requestedQuantity: $fill['requested_quantity'],
                    remainingQuantity: $fill['remaining_quantity'],
                    fillRatio: $fill['fill_ratio'],
                    status: $status,
                ));
            }
            $orders[] = $order;
        }

        $ordersById = [];
        foreach ($orders as $order) {
            $ordersById[$order->id] = $order;
        }
        foreach ($nativeResult['decisions'] as $row) {
            if ($row['observation_order_id'] === 0) {
                continue;
            }
            $order = $ordersById[$row['observation_order_id']] ?? throw new UnexpectedValueException(
                'The native backtest returned an observation for an unknown order.',
            );
            $timestamp = StressTestTimestamp::fromPersistedValue(
                $this->nativeTimestamp($row['timestamp']),
                'backtest observation date',
            )->getOrElseThrow(new LogicException('A valid native backtest timestamp was expected.'));
            if ($row['update_adverse'] === 1) {
                $order->adverseExtreme = Option::some(new BacktestPriceObservation(
                    $row['adverse_price'],
                    $timestamp,
                    $this->runtimeExcursionSource($row['adverse_source']),
                    Option::none(),
                ));
            }
            if ($row['update_favorable'] === 1) {
                $order->favorableExtreme = Option::some(new BacktestPriceObservation(
                    $row['favorable_price'],
                    $timestamp,
                    $this->runtimeExcursionSource($row['favorable_source']),
                    Option::none(),
                ));
            }
            $observedSource = $this->runtimePriceSource($row['observed_price_source']);
            if ($row['update_stop_loss_distance'] === 1 && $row['has_observed_price'] === 1) {
                $order->closestToStopLoss = Option::some(new BacktestPriceObservation(
                    $row['observed_price'],
                    $timestamp,
                    $observedSource,
                    Option::some($row['stop_loss_distance']),
                ));
            }
            if ($row['update_take_profit_distance'] === 1 && $row['has_observed_price'] === 1) {
                $order->closestToTakeProfit = Option::some(new BacktestPriceObservation(
                    $row['observed_price'],
                    $timestamp,
                    $observedSource,
                    Option::some($row['take_profit_distance']),
                ));
            }
        }

        $cashFlowLookup = [];
        foreach ($cashFlows->availableAt($config->to) as $cashFlow) {
            $cashFlowLookup[$cashFlow->id] = $cashFlow;
        }
        $cashFlowRows = [];
        foreach ($nativeResult['cashFlows'] as $row) {
            $cashFlow = $cashFlowLookup[$row['event_id']] ?? throw new UnexpectedValueException(
                'The native backtest returned an unknown cash-flow event.',
            );
            $cashFlowRows[] = [
                'event_id' => $row['event_id'],
                'event_type' => $cashFlow->eventType,
                'ex_date' => $cashFlow->exDate?->format('Y-m-d H:i:s'),
                'recognized_at' => $this->nativeTimestampMicros(
                    $row['timestamp_micros'],
                    $config->from->getTimezone(),
                ),
                'order_id' => $row['order_id'],
                'quantity' => $row['quantity'],
                'amount_per_unit' => $row['amount_per_unit'],
                'amount' => $row['amount'],
            ];
        }

        return new SpecificPairBacktestResult(
            decisions: Vec::fromArray($decisions),
            orders: Vec::fromArray($orders),
            initialCapital: (float) $nativeResult['summary']['initial_capital'],
            quantityUnit: $quantityUnit,
            unitsPerLot: $quantityUnit === 'lot' ? (float) $configuredQuantityMultiplier : 1.0,
            quantityMultiplier: $quantityUnit === 'units' ? 1.0 : (float) $configuredQuantityMultiplier,
            endingCapital: (float) $nativeResult['summary']['ending_capital'],
            executionConfiguration: new BacktestExecutionConfiguration(
                $config->slippage,
                $config->partialFill,
                $config->tradeCosts,
                $config->includeCashFlows,
            ),
            cashFlows: Vec::fromArray($cashFlowRows),
        );
    }

    /**
     * @param  Generator<int, IntrabarSimulationEvent>  $events
     * @param  iterable<int, StrategyDecision>  $decisions
     */
    private function simulate(
        Generator $events,
        iterable $decisions,
        SpecificPairTestConfig $config,
        string $quantityUnit,
        string $configuredQuantityMultiplier,
        CfdContractSpecification $contractSpecification,
        StrategyExecutionContext $context,
        CashFlowDataCollection $cashFlows,
        int $expectedEventCount,
    ): SpecificPairBacktestResult {
        /** @var list<BacktestDecision> $results */
        $results = [];
        /** @var array<int, string> $decisionStatuses */
        $decisionStatuses = [];
        /** @var array<int, string> $decisionRejectionReasons */
        $decisionRejectionReasons = [];
        $orderHistory = Vec::empty();
        $openOrderIndex = null;
        $entryDecisionIndex = null;
        /** @var array{decision: StrategyDecision, decision_index: int, decision_date: string}|null $pendingEntry */
        $pendingEntry = null;
        $currentCapital = $config->initialCapital;
        $cashFlowHistory = [];
        $processedCashFlows = [];
        $slippageCalculator = new SlippageCalculator($config->slippage, $this->native);
        $decisionIterator = $this->decisionIterator($decisions);
        $decisionIterator->rewind();
        $eventIndex = 0;

        while ($decisionIterator->valid()) {
            if (! $events->valid()) {
                throw new UnexpectedValueException('The strategy must return one decision for every intrabar price event.');
            }

            $event = $events->current();
            if (! $event instanceof IntrabarSimulationEvent) {
                throw new UnexpectedValueException('Intrabar simulation yielded an invalid event.');
            }
            $sourceCandle = $event->sourceCandle;
            $candle = $event->executionCandle;
            $currentDecision = $decisionIterator->current();

            if ($sourceCandle->price_date < $config->from) {
                $decisionIterator->next();
                $events->next();
                $eventIndex++;

                continue;
            }

            $remainingEventCapacity = $this->availableCandleCapacity($candle, $config);
            $decision = $this->isActive($candle, $config)
                ? $currentDecision
                : null;
            $hadOpenOrder = $openOrderIndex !== null || $pendingEntry !== null;
            $filledLimitThisCandle = false;

            if ($config->includeCashFlows) {
                foreach ($cashFlows->availableAt($candle->price_date) as $cashFlow) {
                    $order = $openOrderIndex === null
                        ? null
                        : $orderHistory->at($openOrderIndex);
                    $evaluation = $this->native->backtestEvaluateCashFlow(
                        true,
                        $cashFlow->eventType === 'dividend_adjustment',
                        $cashFlow->exDate === null ? null : $this->timestampMicros($cashFlow->exDate),
                        $this->timestampMicros($cashFlow->availableAt),
                        $this->timestampMicros($candle->price_date),
                        match ($cashFlow->status) {
                            'confirmed' => 1,
                            'paid' => 2,
                            default => 0,
                        },
                        isset($processedCashFlows[$cashFlow->id]),
                        $order?->remainingPositionSize,
                        $cashFlow->amountPerUnit,
                        $order === null || $order->signal !== StrategySignal::Short->value,
                    );
                    if (! $evaluation['eligible']) {
                        continue;
                    }

                    $processedCashFlows[$cashFlow->id] = true;
                    if ($order === null) {
                        continue;
                    }

                    $eligibleQuantity = $order->remainingPositionSize;
                    if ($eligibleQuantity <= 0.000000000001) {
                        continue;
                    }

                    $amount = $evaluation['amount'];
                    $currentCapital = $this->native->backtestApplyCapitalAdjustments(
                        $currentCapital,
                        [$amount],
                    );
                    $cashFlowHistory[] = [
                        'event_id' => $cashFlow->id,
                        'event_type' => $cashFlow->eventType,
                        'ex_date' => $cashFlow->exDate->format('Y-m-d H:i:s'),
                        'recognized_at' => $candle->price_date->format('Y-m-d H:i:s'),
                        'order_id' => $order->id,
                        'quantity' => $eligibleQuantity,
                        'amount_per_unit' => $cashFlow->amountPerUnit,
                        'amount' => $amount,
                    ];
                }

            }

            if ($pendingEntry !== null) {
                $limitFill = $this->limitEntryPrice(
                    $candle,
                    $pendingEntry['decision']->signal,
                    $pendingEntry['decision']->limitPrice ?? throw new LogicException('A pending limit entry must have a limit price.'),
                );
                if ($limitFill !== null) {
                    $rejectionReason = null;
                    $opened = $this->openOrder(
                        $pendingEntry['decision'],
                        $limitFill->first(),
                        $limitFill->second(),
                        $candle,
                        $candle->price_date->format('Y-m-d H:i:s'),
                        $pendingEntry['decision_date'],
                        $orderHistory->count() + 1,
                        $currentCapital,
                        $quantityUnit,
                        $configuredQuantityMultiplier,
                        $contractSpecification,
                        $config,
                        $remainingEventCapacity,
                        $slippageCalculator,
                        $rejectionReason,
                    );
                    $entryDecisionIndex = $pendingEntry['decision_index'];
                    $currentCapital = $opened->second();
                    $order = $opened->first()->getOrNull();
                    if ($order === null) {
                        $decisionStatuses[$entryDecisionIndex] = 'rejected';
                        $decisionRejectionReasons[$entryDecisionIndex] = $rejectionReason ?? 'entry_rejected';
                        $entryDecisionIndex = null;
                    } else {
                        $orderHistory = $orderHistory->append($order);
                        $openOrderIndex = $orderHistory->count() - 1;
                        $decisionStatuses[$entryDecisionIndex] = $order->entryStatus();
                    }
                    $pendingEntry = null;
                    $filledLimitThisCandle = $order !== null;
                } elseif ($decision?->signal === StrategySignal::Close) {
                    $decisionStatuses[$pendingEntry['decision_index']] = 'cancelled';
                    $pendingEntry = null;
                }
            }

            if ($openOrderIndex !== null) {
                $order = $orderHistory->at($openOrderIndex);
                $exitWasPending = $order->pendingExitReason->isSome();
                if (! $filledLimitThisCandle
                    && $order->remainingEntryQuantity > 0
                    && $config->partialFill->enabled
                    && ($config->partialFill->mode === PartialFillMode::Volume
                        || $candle->intrabar_phase === IntrabarPhase::Open->value)) {
                    $signal = StrategySignal::from($order->signal);
                    $entry = $order->requestedEntryPrice === null
                        ? $this->entryPrice($candle, $signal)
                        : $this->limitEntryPrice($candle, $signal, $order->requestedEntryPrice);
                    if ($entry !== null) {
                        $fillQuantity = $this->fillQuantity(
                            $order->requestedPositionSize,
                            $order->remainingEntryQuantity,
                            $config,
                            $remainingEventCapacity,
                        );
                        if ($fillQuantity > 0) {
                            $entryPrice = $this->applySlippage(
                                $entry->first(),
                                $fillQuantity,
                                $order->signal === StrategySignal::Long->value,
                                true,
                                $candle,
                                $config,
                                $slippageCalculator,
                            );
                            if ($order->requestedEntryPrice !== null) {
                                $entryPrice = $this->native->capBacktestLimitExecutionPrice(
                                    $entryPrice,
                                    $order->requestedEntryPrice,
                                    $order->signal === StrategySignal::Long->value,
                                );
                            }
                            $this->recordEntryFill(
                                $order,
                                $fillQuantity,
                                $entryPrice,
                                $candle->price_date->format('Y-m-d H:i:s'),
                                $entry->second(),
                            );
                            $entryCosts = $this->transactionCosts($order, $fillQuantity, $entryPrice, $config, 'entry');
                            $this->recordEntryTradeCosts($order, $entryCosts);
                            $currentCapital = $this->applyEntryCostsToCapital($currentCapital, $entryCosts);
                        }
                        $filledLimitThisCandle = $order->requestedEntryPrice !== null;
                        if ($entryDecisionIndex !== null) {
                            $decisionStatuses[$entryDecisionIndex] = $order->entryStatus();
                        }
                    }
                }

                if ($candle->intrabar_phase === IntrabarPhase::Close->value
                    && $order->remainingEntryQuantity > 0
                    && $config->partialFill->enabled
                    && $config->partialFill->unfilledOrderPolicy === UnfilledOrderPolicy::Cancel) {
                    $order->cancelledEntryQuantity += $order->remainingEntryQuantity;
                    $order->remainingEntryQuantity = 0.0;
                }

                if (! $filledLimitThisCandle) {
                    $this->updateOrderPriceObservations($order, $candle);
                }

                $exitResolution = $filledLimitThisCandle
                    ? ['reason' => null, 'price' => null, 'priceSource' => null]
                    : $this->native->resolveBacktestExit(
                        $candle,
                        StrategySignal::from($order->signal),
                        $order->stopLoss,
                        $order->takeProfit,
                        $order->pendingExitReason->getOrElse(null),
                        $order->remainingPositionSize > 0,
                        $decision?->signal === StrategySignal::Close,
                    );
                $closeReason = $exitResolution['reason'];

                if ($closeReason !== null) {
                    $order->cancelledEntryQuantity += $order->remainingEntryQuantity;
                    $order->remainingEntryQuantity = 0.0;
                    $order->pendingExitReason = $order->pendingExitReason->orElse(Option::some($closeReason));
                    $order->pendingExitRequestedQuantity = $order->pendingExitRequestedQuantity
                        ->orElse(Option::some($order->remainingPositionSize));
                    $referencePrice = $exitResolution['price'];
                    $priceSource = $exitResolution['priceSource'] ?? $closeReason;
                    if ($referencePrice === null) {
                        throw new UnexpectedValueException('Cannot calculate trade profit or loss without a closing price.');
                    }
                    $canRetryExit = ! $config->partialFill->enabled
                        || $config->partialFill->mode === PartialFillMode::Volume
                        || ! $exitWasPending
                        || $candle->intrabar_phase === IntrabarPhase::Open->value;
                    $fillQuantity = $canRetryExit
                        ? $this->fillQuantity(
                            $order->pendingExitRequestedQuantity->getOrElseThrow(
                                new LogicException('An exit request must retain its requested quantity while filling.'),
                            ),
                            $order->remainingPositionSize,
                            $config,
                            $remainingEventCapacity,
                        )
                        : 0.0;
                    if ($fillQuantity > 0) {
                        $exitPrice = $this->applySlippage(
                            $referencePrice,
                            $fillQuantity,
                            $order->signal !== StrategySignal::Long->value,
                            false,
                            $candle,
                            $config,
                            $slippageCalculator,
                        );
                        $exitDate = $candle->price_date->format('Y-m-d H:i:s');
                        $exitCosts = $this->transactionCosts($order, $fillQuantity, $exitPrice, $config, 'exit');
                        if ($config->tradeCosts->enabled) {
                            $notionalDaysResult = $this->native->backtestConsumeEntryNotionalDays(
                                $order->entryLots(),
                                min($fillQuantity, $order->remainingPositionSize),
                                $candle->price_date->getTimestamp(),
                            );
                            $order->applyRemainingEntryLots($notionalDaysResult['remainingEntryLots']);
                            $notionalDays = $notionalDaysResult['notionalDays'];
                            $components = $config->tradeCosts->components();
                            if ($order->signal === StrategySignal::Short->value) {
                                $exitCosts['borrow_fee'] = $this->tradeCostCalculator->holding(
                                    $components['borrow_fee'],
                                    $notionalDays,
                                );
                            }
                            $exitCosts['financing_fee'] = $this->tradeCostCalculator->holding(
                                $components['financing_fee'],
                                $notionalDays,
                            );
                        }
                        $fillProfitLoss = $this->recordExitFill(
                            $order,
                            $fillQuantity,
                            $exitPrice,
                            $exitDate,
                            $priceSource,
                            $closeReason,
                            $exitCosts,
                        );
                        $currentCapital = $this->native->backtestApplyCapitalAdjustments(
                            $currentCapital,
                            [$fillProfitLoss],
                        );
                        $order->recordExitCapitalAfter($currentCapital);
                    }

                    if ($order->remainingPositionSize <= 0.000000000001) {
                        $order->remainingPositionSize = 0.0;
                        $order->closeDate = $candle->price_date->format('Y-m-d H:i:s');
                        $order->closeReason = $order->pendingExitReason->getOrElseThrow(
                            new LogicException('A closed order must retain its exit reason.'),
                        );
                        $order->profitLoss = $order->realizedProfitLoss;
                        $order->capitalAfterClose = $currentCapital;
                        $openOrderIndex = null;
                    } elseif ($config->partialFill->unfilledOrderPolicy === UnfilledOrderPolicy::Cancel) {
                        $order->cancelledExitQuantity += $order->remainingPositionSize;
                        $order->pendingExitReason = Option::none();
                        $order->pendingExitRequestedQuantity = Option::none();
                    }
                }
            }

            if (! $hadOpenOrder && $openOrderIndex === null && $decision !== null
                && $pendingEntry === null
                && in_array($decision->signal, [StrategySignal::Long, StrategySignal::Short], true)) {
                $decisionIndex = count($results);
                if ($decision->limitPrice !== null) {
                    $this->validateEntryIntent($decision, $quantityUnit, $configuredQuantityMultiplier);
                    $pendingEntry = [
                        'decision' => $decision,
                        'decision_index' => $decisionIndex,
                        'decision_date' => $candle->price_date->format('Y-m-d H:i:s'),
                    ];
                    $decisionStatuses[$decisionIndex] = 'pending';
                } else {
                    $entry = $this->entryPrice($candle, $decision->signal);
                    $rejectionReason = null;
                    $opened = $this->openOrder(
                        $decision,
                        $entry->first(),
                        $entry->second(),
                        $candle,
                        $candle->price_date->format('Y-m-d H:i:s'),
                        $candle->price_date->format('Y-m-d H:i:s'),
                        $orderHistory->count() + 1,
                        $currentCapital,
                        $quantityUnit,
                        $configuredQuantityMultiplier,
                        $contractSpecification,
                        $config,
                        $remainingEventCapacity,
                        $slippageCalculator,
                        $rejectionReason,
                    );
                    $currentCapital = $opened->second();
                    $order = $opened->first()->getOrNull();
                    if ($order === null) {
                        $decisionStatuses[$decisionIndex] = 'rejected';
                        $decisionRejectionReasons[$decisionIndex] = $rejectionReason ?? 'entry_rejected';
                    } else {
                        $orderHistory = $orderHistory->append($order);
                        $openOrderIndex = $orderHistory->count() - 1;
                        $entryDecisionIndex = $decisionIndex;
                        $decisionStatuses[$decisionIndex] = $order->entryStatus();
                        if ($candle->intrabar_phase === IntrabarPhase::Close->value
                            && $order->remainingEntryQuantity > 0
                            && $config->partialFill->enabled
                            && $config->partialFill->unfilledOrderPolicy === UnfilledOrderPolicy::Cancel) {
                            $order->cancelledEntryQuantity += $order->remainingEntryQuantity;
                            $order->remainingEntryQuantity = 0.0;
                            $decisionStatuses[$decisionIndex] = $order->entryStatus();
                        }
                    }
                }
            }

            if ($decision !== null) {
                $decisionIndex = count($results);
                $results[] = new BacktestDecision(
                    candle: $candle,
                    entered: $decision->signal !== StrategySignal::None
                        && ($decisionStatuses[$decisionIndex] ?? null) !== 'rejected',
                    signal: $decision->signal,
                    quantity: Option::from($decision->quantity),
                    quantityUnit: $quantityUnit,
                    stopLoss: Option::from($decision->stopLoss),
                    takeProfit: Option::from($decision->takeProfit),
                    entryOrderStatus: $decisionStatuses[$decisionIndex] ?? null,
                    entryLimitPrice: $decision->limitPrice,
                    entryRejectionReason: $decisionRejectionReasons[$decisionIndex] ?? null,
                );
            }

            $context->currentCapital = $currentCapital;
            $decisionIterator->next();
            $events->next();
            $eventIndex++;
        }

        if ($eventIndex !== $expectedEventCount) {
            throw new UnexpectedValueException(
                "The strategy must return one decision for every intrabar price event; expected {$expectedEventCount}, processed {$eventIndex}.",
            );
        }

        return new SpecificPairBacktestResult(
            decisions: Vec::fromArray(array_map(
                static fn (BacktestDecision $decision, int $index): BacktestDecision => $decision->withEntryOrderStatus(
                    $decisionStatuses[$index] ?? null,
                    $decisionRejectionReasons[$index] ?? null,
                ),
                $results,
                array_keys($results),
            )),
            orders: $orderHistory,
            initialCapital: $config->initialCapital,
            quantityUnit: $quantityUnit,
            unitsPerLot: $quantityUnit === 'lot' ? (float) $configuredQuantityMultiplier : 1.0,
            quantityMultiplier: $quantityUnit === 'units' ? 1.0 : (float) $configuredQuantityMultiplier,
            endingCapital: $currentCapital,
            executionConfiguration: new BacktestExecutionConfiguration(
                $config->slippage,
                $config->partialFill,
                $config->tradeCosts,
                $config->includeCashFlows,
            ),
            cashFlows: Vec::fromArray($cashFlowHistory),
        );
    }

    private function timestampMicros(\DateTimeInterface $timestamp): int
    {
        return ($timestamp->getTimestamp() * 1_000_000) + (int) $timestamp->format('u');
    }

    private function runtimeSignal(int $signal): StrategySignal
    {
        return match ($signal) {
            0 => StrategySignal::None,
            1 => StrategySignal::Long,
            2 => StrategySignal::Short,
            default => throw new UnexpectedValueException('The native backtest returned an unsupported strategy signal.'),
        };
    }

    private function runtimeEntryStatus(int $status): ?string
    {
        return match ($status) {
            0 => null,
            1 => 'filled',
            2 => 'partially_filled',
            3 => 'pending',
            4 => 'rejected',
            5 => 'cancelled',
            default => throw new UnexpectedValueException('The native backtest returned an unsupported entry status.'),
        };
    }

    private function runtimeFillStatus(int $status): string
    {
        return match ($status) {
            1 => 'filled',
            2 => 'partially_filled',
            default => throw new UnexpectedValueException('The native backtest returned an unsupported fill status.'),
        };
    }

    private function runtimeExitReason(int $reason): string
    {
        return match ($reason) {
            1 => 'stop_loss',
            2 => 'take_profit',
            3 => 'close',
            default => throw new UnexpectedValueException('The native backtest returned an unsupported exit reason.'),
        };
    }

    private function runtimeExcursionSource(int $source): StressTestPriceSource
    {
        return match ($source) {
            0 => StressTestPriceSource::Low,
            1 => StressTestPriceSource::High,
            2 => StressTestPriceSource::BidLow,
            3 => StressTestPriceSource::BidHigh,
            4 => StressTestPriceSource::AskLow,
            5 => StressTestPriceSource::AskHigh,
            default => throw new UnexpectedValueException('The native backtest returned an unsupported excursion source.'),
        };
    }

    private function runtimePriceSource(int $source): StressTestPriceSource
    {
        $phaseNames = ['open', 'low', 'mid_low', 'midpoint', 'mid_high', 'high', 'close'];
        if ($source >= 0 && $source <= 6) {
            $source = $phaseNames[$source];
        } elseif ($source >= 7 && $source <= 13) {
            $source = 'bid_'.$phaseNames[$source - 7];
        } elseif ($source >= 14 && $source <= 20) {
            $source = 'ask_'.$phaseNames[$source - 14];
        } else {
            throw new UnexpectedValueException('The native backtest returned an unsupported execution price source.');
        }

        return StressTestPriceSource::tryFrom($source)
            ?? throw new UnexpectedValueException('The native backtest returned an unsupported execution price source.');
    }

    private function runtimeExitPriceSource(int $source, int $phase): string
    {
        $phaseNames = ['open', 'low', 'mid_low', 'midpoint', 'mid_high', 'high', 'close'];
        if (! isset($phaseNames[$phase])) {
            throw new UnexpectedValueException('The native backtest returned an unsupported fill phase.');
        }

        return match ($source) {
            1 => 'bid_'.$phaseNames[$phase],
            2 => 'ask_'.$phaseNames[$phase],
            3 => $phaseNames[$phase],
            4 => 'stop_loss',
            5 => 'take_profit',
            default => throw new UnexpectedValueException('The native backtest returned an unsupported exit price source.'),
        };
    }

    /**
     * @param  list<float>  $values
     * @param  list<string>  $names
     * @return array<string, float>
     */
    private function runtimeTradeCosts(array $values, array $names): array
    {
        $costs = array_combine($names, $values);
        if ($costs === false) {
            throw new UnexpectedValueException('The native backtest returned an invalid transaction-cost vector.');
        }

        return array_filter($costs, static fn (float $cost): bool => $cost > 0);
    }

    private function nativeTimestamp(string $timestamp): string
    {
        if (strlen($timestamp) < 19) {
            throw new UnexpectedValueException('The native backtest returned an invalid timestamp.');
        }

        return substr($timestamp, 0, 19);
    }

    private function nativeTimestampMicros(int $timestampMicros, \DateTimeZone $timezone): string
    {
        $seconds = intdiv($timestampMicros, 1_000_000);

        return (new \DateTimeImmutable('@'.$seconds))->setTimezone($timezone)->format('Y-m-d H:i:s');
    }

    private function validateEntryIntent(
        StrategyDecision $decision,
        string $quantityUnit,
        string $configuredQuantityMultiplier,
    ): void {
        $this->assertValidEntryDecision(
            $decision,
            $decision->limitPrice ?? throw new LogicException('A limit entry must have a limit price.'),
            $quantityUnit,
            $configuredQuantityMultiplier,
        );
    }

    /**
     * @return Pair<Option<BacktestOrderHistoryEntry>, float>
     */
    private function openOrder(
        StrategyDecision $decision,
        float $entryPrice,
        string $entryPriceSource,
        MarketPrice $candle,
        string $openDate,
        string $decisionDate,
        int $id,
        float $capital,
        string $quantityUnit,
        string $configuredQuantityMultiplier,
        CfdContractSpecification $contractSpecification,
        SpecificPairTestConfig $config,
        ?float &$remainingCandleCapacity,
        SlippageCalculator $slippageCalculator,
        ?string &$rejectionReason,
    ): Pair {
        $rejectionReason = null;
        $requestedEntryPrice = $decision->limitPrice ?? $entryPrice;
        $this->assertValidEntryDecision(
            $decision,
            $requestedEntryPrice,
            $quantityUnit,
            $configuredQuantityMultiplier,
        );
        if ($decision->stopLoss === null || Number::of($entryPrice)->sub($decision->stopLoss)->abs()->compare(0) <= 0) {
            throw new UnexpectedValueException('Cannot size an order when entry and stop-loss prices are equal.');
        }

        $positionMultiplier = $quantityUnit === 'units' ? 1.0 : (float) $configuredQuantityMultiplier;
        $preparedEntry = $this->native->prepareBacktestEntry(
            (float) $decision->quantity,
            $contractSpecification->quantityStep,
            $contractSpecification->minimumQuantity,
            $positionMultiplier,
            $contractSpecification->pnlPerPriceUnit(),
            $requestedEntryPrice,
            $decision->stopLoss,
        );
        if ($preparedEntry['rejectionReason'] !== null) {
            $rejectionReason = $preparedEntry['rejectionReason'];

            return Pair::of(Option::none(), $capital);
        }

        $strategyQuantity = $preparedEntry['strategyQuantity'];
        $requestedPositionSize = $preparedEntry['requestedPositionSize'];
        $pnlMultiplier = $preparedEntry['pnlMultiplier'];
        $order = new BacktestOrderHistoryEntry(
            id: $id,
            signal: $decision->signal->value,
            openDate: $openDate,
            entryPrice: $entryPrice,
            entryPriceSource: $entryPriceSource,
            stopLoss: $decision->stopLoss,
            takeProfit: $decision->takeProfit,
            strategyQuantity: $strategyQuantity,
            quantityUnit: $quantityUnit,
            quantityMultiplier: $positionMultiplier,
            pnlMultiplier: $pnlMultiplier,
            requestedRiskAmount: $preparedEntry['requestedRiskAmount'],
            positionSize: 0.0,
            requestedPositionSize: $requestedPositionSize,
            capitalAtOpen: $capital,
            requestedEntryPrice: $decision->limitPrice,
            decisionDate: $decisionDate,
        );
        $fillQuantity = $this->fillQuantity(
            $requestedPositionSize,
            $requestedPositionSize,
            $config,
            $remainingCandleCapacity,
        );
        if ($fillQuantity > 0) {
            $entryPrice = $this->applySlippage(
                $entryPrice,
                $fillQuantity,
                $decision->signal === StrategySignal::Long,
                true,
                $candle,
                $config,
                $slippageCalculator,
            );
            if ($decision->limitPrice !== null) {
                $entryPrice = $this->native->capBacktestLimitExecutionPrice(
                    $entryPrice,
                    $decision->limitPrice,
                    $decision->signal === StrategySignal::Long,
                );
            }
        }
        $margin = $this->native->checkBacktestInitialMargin(
            $requestedPositionSize,
            $entryPrice,
            $contractSpecification->initialMarginRate,
            $capital,
        );
        $order->requestedInitialMargin = $margin['requiredInitialMargin'];
        if (! $margin['hasSufficientCapital']) {
            $rejectionReason = 'insufficient_initial_margin';

            return Pair::of(Option::none(), $capital);
        }
        if ($fillQuantity > 0) {
            $this->recordEntryFill(
                $order,
                $fillQuantity,
                $entryPrice,
                $openDate,
                $entryPriceSource,
            );
            $fillCosts = $this->transactionCosts($order, $fillQuantity, $entryPrice, $config, 'entry');
            $this->recordEntryTradeCosts($order, $fillCosts);
            $capital = $this->applyEntryCostsToCapital($capital, $fillCosts);
        }

        return Pair::of(Option::some($order), $capital);
    }

    private function recordEntryFill(
        BacktestOrderHistoryEntry $order,
        float $quantity,
        float $price,
        string $date,
        string $source,
    ): void {
        $accounting = $this->native->backtestRecordEntryFill(
            $order->entryPrice,
            $order->positionSize,
            $order->remainingPositionSize,
            $order->remainingEntryQuantity,
            $quantity,
            $price,
            $order->stopLoss,
            $order->pnlMultiplier,
        );
        $order->recordEntryFill($quantity, $price, $date, $source, $accounting);
    }

    /** @param array<string, float> $tradeCosts */
    private function recordExitFill(
        BacktestOrderHistoryEntry $order,
        float $quantity,
        float $price,
        string $date,
        string $source,
        string $reason,
        array $tradeCosts,
    ): float {
        $accounting = $this->native->backtestRecordExitFill(
            $order->entryPrice,
            $price,
            $quantity,
            $order->pnlMultiplier,
            $order->signal === StrategySignal::Long->value,
            $order->remainingPositionSize,
            $order->closedPositionSize,
            $order->closePrice,
            $order->realizedProfitLoss,
            $order->grossRealizedProfitLoss,
            array_values($tradeCosts),
        );
        $updatedTradeCostTotals = $this->accumulateTradeCostTotals($order, $tradeCosts);

        return $order->recordExitFill(
            $price,
            $date,
            $source,
            $reason,
            $tradeCosts,
            accounting: $accounting,
            updatedTradeCostTotals: $updatedTradeCostTotals,
        );
    }

    /** @param array<string, float> $entryCosts */
    private function applyEntryCostsToCapital(float $capital, array $entryCosts): float
    {
        return $this->native->backtestApplyCapitalAdjustments(
            $capital,
            array_map(static fn (float $cost): float => -$cost, array_values($entryCosts)),
        );
    }

    /** @param array<string, float> $entryCosts */
    private function recordEntryTradeCosts(
        BacktestOrderHistoryEntry $order,
        array $entryCosts,
    ): void {
        $realizedProfitLoss = $this->native->backtestApplyCapitalAdjustments(
            $order->realizedProfitLoss,
            array_map(static fn (float $cost): float => -$cost, array_values($entryCosts)),
        );
        $updatedTradeCostTotals = $this->accumulateTradeCostTotals($order, $entryCosts);
        $order->recordEntryTradeCosts($entryCosts, $realizedProfitLoss, $updatedTradeCostTotals);
    }

    /** @param array<string, float> $tradeCosts
     * @return array<string, float>
     */
    private function accumulateTradeCostTotals(
        BacktestOrderHistoryEntry $order,
        array $tradeCosts,
    ): array {
        $components = array_keys($order->tradeCostTotals);
        if (array_diff(array_keys($tradeCosts), $components) !== []) {
            throw new UnexpectedValueException('Trade costs contain an unsupported order component.');
        }

        $totals = $this->native->backtestAccumulateTradeCostTotals(
            array_values($order->tradeCostTotals),
            array_map(
                static fn (string $component): float => $tradeCosts[$component] ?? 0.0,
                $components,
            ),
        );

        return array_combine($components, $totals);
    }

    private function availableCandleCapacity(
        MarketPrice $candle,
        SpecificPairTestConfig $config,
    ): ?float {
        if (! $config->partialFill->enabled || $config->partialFill->mode !== PartialFillMode::Volume) {
            return null;
        }

        return $this->native->backtestCandleCapacity(
            $candle->volume,
            $candle->volume_type,
            $config->partialFill->maxParticipationRate,
        );
    }

    private function fillQuantity(
        Number|int|float|string $requestedQuantity,
        Number|int|float|string $remainingQuantity,
        SpecificPairTestConfig $config,
        ?float &$remainingCandleCapacity,
    ): float {
        if (! $config->partialFill->enabled) {
            return $this->partialFill->quantity($requestedQuantity, $remainingQuantity, 1);
        }

        if ($config->partialFill->mode === PartialFillMode::Fixed) {
            return $this->partialFill->quantity(
                $requestedQuantity,
                $remainingQuantity,
                $config->partialFill->ratio,
            );
        }

        $capacity = $remainingCandleCapacity ?? 0.0;
        $quantity = $this->partialFill->quantityFromCapacity(
            $requestedQuantity,
            $remainingQuantity,
            $capacity,
        );
        $remainingCandleCapacity = max(
            0.0,
            (float) Number::of($capacity)->sub($quantity)->value(),
        );

        return $quantity;
    }

    private function assertValidEntryDecision(
        StrategyDecision $decision,
        float $referencePrice,
        string $quantityUnit,
        string $configuredQuantityMultiplier,
    ): void {
        if ($decision->stopLoss === null || $decision->takeProfit === null) {
            throw new UnexpectedValueException('An entry signal must include stop-loss and take-profit values.');
        }
        if (Number::of($referencePrice)->sub($decision->stopLoss)->abs()->compare(0) <= 0) {
            throw new UnexpectedValueException('Cannot size an order when entry and stop-loss prices are equal.');
        }
        if (! is_numeric($decision->quantity) || Number::of($decision->quantity)->compare(0) <= 0) {
            throw new UnexpectedValueException('An entry signal must include a positive quantity.');
        }
        $quantityMultiplier = $quantityUnit === 'units' ? '1' : $configuredQuantityMultiplier;
        if (Number::of($quantityMultiplier)->compare(0) <= 0) {
            throw new UnexpectedValueException("A {$quantityUnit}-based market pair must have a positive quantity multiplier.");
        }
    }

    /** @return Pair<float, string>|null */
    private function limitEntryPrice(
        MarketPrice $candle,
        StrategySignal $signal,
        float $limitPrice,
    ): ?Pair {
        $isBuy = $signal === StrategySignal::Long;
        $observation = $this->native->observeBacktestIntrabarPrice($candle, $isBuy ? 'ask' : 'bid');
        $referencePrice = $this->native->resolveBacktestLimitEntry(
            $observation['price'],
            $limitPrice,
            $isBuy,
            $candle->intrabar_phase === IntrabarPhase::Open->value,
        );
        if ($referencePrice === null) {
            return null;
        }

        return Pair::of($referencePrice, $observation['source']);
    }

    /**
     * @return array<string, float>
     */
    private function transactionCosts(
        BacktestOrderHistoryEntry $order,
        float $positionQuantity,
        float $price,
        SpecificPairTestConfig $config,
        string $side,
    ): array {
        if (! $config->tradeCosts->enabled) {
            return [];
        }

        $components = $config->tradeCosts->components();
        $names = ['commission', 'exchange_fee', 'clearing_fee', 'regulatory_fee', 'transaction_tax'];
        $transactionComponents = array_map(
            static fn (string $name) => $components[$name],
            $names,
        );
        $alreadyCharged = array_map(
            static fn (string $name): bool => $order->orderCostAlreadyCharged($name, $side),
            $names,
        );
        $result = $this->native->backtestTransactionCosts(
            $transactionComponents,
            $alreadyCharged,
            $side,
            $positionQuantity,
            $order->quantityMultiplier,
            $price,
        );
        $costs = [];
        foreach ($names as $index => $name) {
            $costs[$name] = $result['costs'][$index];
            if ($result['newlyCharged'][$index]) {
                $order->markOrderCostCharged($name, $side);
            }
        }

        return $costs;
    }

    private function updateOrderPriceObservations(BacktestOrderHistoryEntry $order, MarketPrice $candle): void
    {
        $isLong = $order->signal === StrategySignal::Long->value;
        $observation = $this->native->observeBacktestIntrabarPrice($candle, $isLong ? 'bid' : 'ask');
        $value = $observation['price'];
        $previousAdverse = $order->adverseExtreme->getOrNull();
        $previousFavorable = $order->favorableExtreme->getOrNull();
        $previousStopLoss = $order->closestToStopLoss->getOrNull();
        $previousTakeProfit = $order->closestToTakeProfit->getOrNull();
        $updates = $this->native->backtestUpdateExcursionExtremes(
            $isLong,
            $this->nativeNumber($candle->bid_low),
            $this->nativeNumber($candle->bid_high),
            $this->nativeNumber($candle->ask_low),
            $this->nativeNumber($candle->ask_high),
            $this->nativeNumber($candle->low),
            $this->nativeNumber($candle->high),
            $previousAdverse?->price,
            $previousFavorable?->price,
            $value,
            $order->stopLoss,
            $order->takeProfit,
            $previousStopLoss === null ? null : $previousStopLoss->distance->getOrElse(0.0),
            $previousTakeProfit === null ? null : $previousTakeProfit->distance->getOrElse(0.0),
        );
        $timestamp = null;
        $getTimestamp = function () use (&$timestamp, $candle): StressTestTimestamp {
            return $timestamp ??= StressTestTimestamp::fromPersistedValue(
                $candle->price_date->format('Y-m-d H:i:s'),
                'backtest observation date',
            )->getOrElseThrow(new LogicException('A valid candle timestamp was expected.'));
        };

        if ($updates['adverse'] !== null) {
            $priceSource = StressTestPriceSource::tryFrom($updates['adverse']['source']);
            if ($priceSource === null) {
                throw new UnexpectedValueException('Unsupported adverse-excursion price source.');
            }
            $order->adverseExtreme = Option::some(new BacktestPriceObservation(
                $updates['adverse']['price'],
                $getTimestamp(),
                $priceSource,
                Option::none(),
            ));
        }
        if ($updates['favorable'] !== null) {
            $priceSource = StressTestPriceSource::tryFrom($updates['favorable']['source']);
            if ($priceSource === null) {
                throw new UnexpectedValueException('Unsupported favorable-excursion price source.');
            }
            $order->favorableExtreme = Option::some(new BacktestPriceObservation(
                $updates['favorable']['price'],
                $getTimestamp(),
                $priceSource,
                Option::none(),
            ));
        }

        if ($updates['stopLoss'] !== null && $value !== null) {
            $priceSource = StressTestPriceSource::tryFrom($observation['source']);
            if ($priceSource === null) {
                throw new UnexpectedValueException('Unsupported intrabar price observation source.');
            }
            $order->closestToStopLoss = Option::some(new BacktestPriceObservation(
                $value,
                $getTimestamp(),
                $priceSource,
                Option::some($updates['stopLoss']),
            ));
        }
        if ($updates['takeProfit'] !== null && $value !== null) {
            $priceSource = StressTestPriceSource::tryFrom($observation['source']);
            if ($priceSource === null) {
                throw new UnexpectedValueException('Unsupported intrabar price observation source.');
            }
            $order->closestToTakeProfit = Option::some(new BacktestPriceObservation(
                $value,
                $getTimestamp(),
                $priceSource,
                Option::some($updates['takeProfit']),
            ));
        }
    }

    private function nativeNumber(mixed $value): float
    {
        return is_numeric($value) && is_finite((float) $value) ? (float) $value : NAN;
    }

    private function applySlippage(
        float $referencePrice,
        float $filledQuantity,
        bool $isBuy,
        bool $isEntry,
        MarketPrice $candle,
        SpecificPairTestConfig $config,
        SlippageCalculator $slippageCalculator,
    ): float {
        if (! $config->slippage->enabled) {
            return $referencePrice;
        }

        $pipSize = $config->slippage->pipSize ?? (strtoupper($config->quote) === 'JPY' ? 0.01 : 0.0001);

        return $slippageCalculator->apply(
            $referencePrice,
            $filledQuantity,
            $pipSize,
            $isBuy,
            $isEntry,
            $candle,
        );
    }

    /**
     * @return Pair<float, string>
     */
    private function entryPrice(MarketPrice $candle, StrategySignal $signal): Pair
    {
        $quoteSide = $signal === StrategySignal::Long ? 'ask' : 'bid';
        $observation = $this->native->observeBacktestIntrabarPrice($candle, $quoteSide);
        $price = $observation['price'];
        if ($price === null) {
            throw new UnexpectedValueException("Cannot open an order because the intrabar point has no usable {$quoteSide} or midpoint price.");
        }

        return Pair::of($price, $observation['source']);
    }

    private function isActive(MarketPrice $candle, SpecificPairTestConfig $config): bool
    {
        $timestamp = $candle->price_date;

        if ($config->excludedDays->contains((int) $timestamp->format('N'))) {
            return false;
        }

        return $config->activeSchedule->includes($timestamp);
    }

    /**
     * @param  iterable<int, StrategyDecision>  $decisions
     * @return Iterator<int, StrategyDecision>
     */
    private function decisionIterator(iterable $decisions): Iterator
    {
        if ($decisions instanceof Iterator) {
            return $decisions;
        }

        if ($decisions instanceof Traversable) {
            return new IteratorIterator($decisions);
        }

        if (is_array($decisions)) {
            return new ArrayIterator($decisions);
        }

        throw new UnexpectedValueException('Strategy decisions must be provided as an iterator.');
    }

    /**
     * @param  Generator<int, IntrabarSimulationEvent>  $events
     * @return Generator<int, StrategyMarketEvent>
     */
    private function strategyEvents(Generator $events): Generator
    {
        foreach ($events as $event) {
            yield $event->strategyEvent;
        }
    }

    /**
     * @param  Generator<int, IntrabarSimulationEvent>  $events
     * @param  iterable<int, StrategyDecision>  $decisions
     * @return iterable<int, StrategyDecision>
     */
    private function normalizeLegacyCandleDecisions(
        iterable $decisions,
        int $candleCount,
    ): iterable {
        if ($decisions instanceof Generator) {
            return $decisions;
        }
        if ($decisions instanceof Vec) {
            $legacyDecisions = $decisions;
        } elseif ($decisions instanceof Traversable) {
            $legacyDecisions = Vec::fromArray(iterator_to_array($decisions, false));
        } elseif (is_array($decisions)) {
            $legacyDecisions = Vec::fromArray($decisions);
        } else {
            return $decisions;
        }

        if ($legacyDecisions->count() === $candleCount * count(IntrabarPhase::cases())) {
            return $legacyDecisions;
        }
        if ($legacyDecisions->count() !== $candleCount) {
            throw new UnexpectedValueException('Strategies must return one decision per intrabar event or one legacy decision per candle.');
        }

        return $this->expandLegacyCandleDecisions($legacyDecisions);
    }

    /**
     * @param  Vec<StrategyDecision>  $decisions
     * @return Generator<int, StrategyDecision>
     */
    private function expandLegacyCandleDecisions(Vec $decisions): Generator
    {
        $noDecision = new StrategyDecision(StrategySignal::None, null, null);

        foreach ($decisions as $decision) {
            foreach (IntrabarPhase::cases() as $phase) {
                yield $phase === IntrabarPhase::Open ? $decision : $noDecision;
            }
        }
    }
}
