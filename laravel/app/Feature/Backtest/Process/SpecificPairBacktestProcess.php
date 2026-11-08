<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Process;

use App\Feature\Backtest\Config\PartialFillMode;
use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\Backtest\Config\UnfilledOrderPolicy;
use App\Feature\Backtest\Data\BacktestDecision;
use App\Feature\Backtest\Data\BacktestExecutionConfiguration;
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

    public function __construct(
        private readonly Strategy $strategy,
        ?BuildIntrabarSimulationEventsProcess $buildIntrabarEvents = null,
    ) {
        $this->partialFill = new PartialFill;
        $this->tradeCostCalculator = new TradeCostCalculator;
        $this->buildIntrabarEvents = $buildIntrabarEvents ?? new BuildIntrabarSimulationEventsProcess;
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
        $strategyEvents = $this->buildIntrabarEvents->execute($candles);
        $decisions = $this->strategy->execute($this->strategyEvents($strategyEvents), $context);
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
        $slippageCalculator = new SlippageCalculator($config->slippage);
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
                    if ($cashFlow->eventType !== 'dividend_adjustment'
                        || $cashFlow->exDate === null
                        || $cashFlow->exDate > $candle->price_date
                        || $cashFlow->availableAt > $cashFlow->exDate
                        || ! in_array($cashFlow->status, ['confirmed', 'paid'], true)
                        || isset($processedCashFlows[$cashFlow->id])) {
                        continue;
                    }

                    $processedCashFlows[$cashFlow->id] = true;
                    if ($openOrderIndex === null) {
                        continue;
                    }

                    $order = $orderHistory->at($openOrderIndex);
                    $eligibleQuantity = $order->remainingPositionSize;
                    if ($eligibleQuantity <= 0.000000000001) {
                        continue;
                    }

                    $direction = $order->signal === StrategySignal::Short->value ? -1.0 : 1.0;
                    $amount = $cashFlow->amountPerUnit
                        * $eligibleQuantity
                        * $direction;
                    $currentCapital = (float) Number::of($currentCapital)->add($amount)->value();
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
                                $entryPrice = $order->signal === StrategySignal::Long->value
                                    ? min($order->requestedEntryPrice, $entryPrice)
                                    : max($order->requestedEntryPrice, $entryPrice);
                            }
                            $order->recordEntryFill(
                                $fillQuantity,
                                $entryPrice,
                                $candle->price_date->format('Y-m-d H:i:s'),
                                $entry->second(),
                            );
                            $entryCosts = $this->transactionCosts($order, $fillQuantity, $entryPrice, $config, 'entry');
                            $order->recordEntryTradeCosts($entryCosts);
                            $currentCapital = (float) Number::of($currentCapital)
                                ->sub($this->sumCosts($entryCosts))
                                ->value();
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
                    $this->updateClosestToStopLoss($order, $candle);
                    $this->updateClosestToTakeProfit($order, $candle);
                    $this->updateExcursionExtremes($order, $candle);
                }

                $closeReason = $filledLimitThisCandle
                    ? null
                    : ($order->pendingExitReason->getOrElse(null) ?? (
                        $order->remainingPositionSize > 0
                            ? $this->getPriceExitReason($order, $candle)
                            : null
                    ));

                if ($closeReason === null && $decision?->signal === StrategySignal::Close) {
                    $closeReason = 'close';
                }

                if ($closeReason !== null) {
                    $order->cancelledEntryQuantity += $order->remainingEntryQuantity;
                    $order->remainingEntryQuantity = 0.0;
                    $order->pendingExitReason = $order->pendingExitReason->orElse(Option::some($closeReason));
                    $order->pendingExitRequestedQuantity = $order->pendingExitRequestedQuantity
                        ->orElse(Option::some($order->remainingPositionSize));
                    $close = $this->closePrice($order, $candle, $closeReason);
                    $referencePrice = $close->first()->getOrNull();
                    $priceSource = $close->second();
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
                            $notionalDays = $order->consumeEntryNotionalDays($fillQuantity, $exitDate);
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
                        $fillProfitLoss = $order->recordExitFill(
                            $fillQuantity,
                            $exitPrice,
                            $exitDate,
                            $priceSource,
                            $closeReason,
                            $exitCosts,
                        );
                        $currentCapital = (float) Number::of($currentCapital)
                            ->add($fillProfitLoss)
                            ->value();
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

        $quantityStep = $contractSpecification->quantityStep;
        $strategyQuantity = (float) $decision->quantity;
        $strategyQuantity = round(floor(($strategyQuantity + $quantityStep * 1.0e-9) / $quantityStep) * $quantityStep, 12);
        if ($strategyQuantity < $contractSpecification->minimumQuantity) {
            $rejectionReason = 'below_minimum_quantity';

            return Pair::of(Option::none(), $capital);
        }
        $positionMultiplier = $quantityUnit === 'units' ? 1.0 : (float) $configuredQuantityMultiplier;
        $pnlMultiplier = $contractSpecification->pnlPerPriceUnit() / $positionMultiplier;
        $requestedPositionSize = Number::of($strategyQuantity)->mul($positionMultiplier);
        $riskAmount = Number::of($requestedEntryPrice)
            ->sub($decision->stopLoss)
            ->abs()
            ->mul($requestedPositionSize)
            ->mul($pnlMultiplier);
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
            requestedRiskAmount: (float) $riskAmount->value(),
            positionSize: 0.0,
            requestedPositionSize: (float) $requestedPositionSize->value(),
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
                $entryPrice = $decision->signal === StrategySignal::Long
                    ? min($decision->limitPrice, $entryPrice)
                    : max($decision->limitPrice, $entryPrice);
            }
        }
        $requiredMargin = $contractSpecification->marginFor(
            (float) $requestedPositionSize->value(),
            $entryPrice,
        );
        $order->requestedInitialMargin = $requiredMargin;
        if ($requiredMargin > $capital) {
            $rejectionReason = 'insufficient_initial_margin';

            return Pair::of(Option::none(), $capital);
        }
        if ($fillQuantity > 0) {
            $order->recordEntryFill($fillQuantity, $entryPrice, $openDate, $entryPriceSource);
            $fillCosts = $this->transactionCosts($order, $fillQuantity, $entryPrice, $config, 'entry');
            $order->recordEntryTradeCosts($fillCosts);
            $capital = (float) Number::of($capital)->sub($this->sumCosts($fillCosts))->value();
        }

        return Pair::of(Option::some($order), $capital);
    }

    private function availableCandleCapacity(
        MarketPrice $candle,
        SpecificPairTestConfig $config,
    ): ?float {
        if (! $config->partialFill->enabled || $config->partialFill->mode !== PartialFillMode::Volume) {
            return null;
        }

        $volume = $candle->volume;
        if ($volume === null) {
            return 0.0;
        }
        if (! is_numeric($volume) || ! is_finite((float) $volume) || (float) $volume < 0) {
            throw new UnexpectedValueException('Volume-based partial fills require finite, non-negative candle volume.');
        }
        if ($candle->volume_type === 'tick') {
            throw new UnexpectedValueException('Tick volume is not traded quantity and cannot be used for volume-based partial fills.');
        }
        if ($candle->volume_type === null) {
            return 0.0;
        }
        if ($candle->volume_type !== 'traded') {
            throw new UnexpectedValueException("Unsupported candle volume type: {$candle->volume_type}.");
        }

        return (float) Number::of((string) $volume)
            ->mul($config->partialFill->maxParticipationRate)
            ->value();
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
        $observation = $this->observedIntrabarPrice($candle, $isBuy ? 'ask' : 'bid');
        $pointPrice = $observation->first()->getOrNull();
        if ($pointPrice === null || ($isBuy ? $pointPrice > $limitPrice : $pointPrice < $limitPrice)) {
            return null;
        }

        $isOpen = $candle->intrabar_phase === IntrabarPhase::Open->value;
        $openIsBetter = $isOpen && ($isBuy ? $pointPrice <= $limitPrice : $pointPrice >= $limitPrice);
        $referencePrice = $openIsBetter ? $pointPrice : $limitPrice;
        $priceSource = $observation->second();

        return Pair::of($referencePrice, $priceSource);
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

        $costs = [];
        $tradeQuantity = (float) Number::of($positionQuantity)->div($order->quantityMultiplier)->value();
        $transactionValue = (float) Number::of($positionQuantity)
            ->mul($price)
            ->value();
        foreach (['commission', 'exchange_fee', 'clearing_fee', 'regulatory_fee', 'transaction_tax'] as $name) {
            $component = $config->tradeCosts->components()[$name];
            if ($component->appliesTo !== 'both' && $component->appliesTo !== $side) {
                $costs[$name] = 0.0;

                continue;
            }
            $isOrderCost = $component->method !== 'per_order'
                || ! $order->orderCostAlreadyCharged($name, $side);
            $costs[$name] = $this->tradeCostCalculator->transaction(
                $component,
                $tradeQuantity,
                $transactionValue,
                $isOrderCost,
            );
            if ($component->enabled && $component->method === 'per_order' && $isOrderCost) {
                $order->markOrderCostCharged($name, $side);
            }
        }

        return $costs;
    }

    /** @param array<string, float> $costs */
    private function sumCosts(array $costs): Number
    {
        return array_reduce(
            $costs,
            static fn (Number $total, float $cost): Number => $total->add($cost),
            Number::of(0),
        );
    }

    private function updateClosestToStopLoss(BacktestOrderHistoryEntry $order, MarketPrice $candle): void
    {
        $isLong = $order->signal === StrategySignal::Long->value;
        $observation = $this->observedIntrabarPrice($candle, $isLong ? 'bid' : 'ask');
        $value = $observation->first()->getOrNull();
        if ($value === null) {
            return;
        }

        $distance = round(abs($value - $order->stopLoss), 6);
        $previous = $order->closestToStopLoss->getOrNull();
        if ($previous === null || $distance < $previous->distance->getOrElse(0.0)) {
            $priceSource = StressTestPriceSource::tryFrom($observation->second());
            if ($priceSource === null) {
                throw new UnexpectedValueException('Unsupported intrabar stop observation source.');
            }
            $order->closestToStopLoss = Option::some(new BacktestPriceObservation(
                $value,
                StressTestTimestamp::fromPersistedValue(
                    $candle->price_date->format('Y-m-d H:i:s'),
                    'backtest observation date',
                )->getOrElseThrow(new LogicException('A valid candle timestamp was expected.')),
                $priceSource,
                Option::some($distance),
            ));
        }
    }

    private function updateClosestToTakeProfit(BacktestOrderHistoryEntry $order, MarketPrice $candle): void
    {
        $isLong = $order->signal === StrategySignal::Long->value;
        $observation = $this->observedIntrabarPrice($candle, $isLong ? 'bid' : 'ask');
        $value = $observation->first()->getOrNull();
        if ($value === null) {
            return;
        }

        $distance = round(abs($value - $order->takeProfit), 6);
        $previous = $order->closestToTakeProfit->getOrNull();
        if ($previous === null || $distance < $previous->distance->getOrElse(0.0)) {
            $priceSource = StressTestPriceSource::tryFrom($observation->second());
            if ($priceSource === null) {
                throw new UnexpectedValueException('Unsupported intrabar take-profit observation source.');
            }
            $order->closestToTakeProfit = Option::some(new BacktestPriceObservation(
                $value,
                StressTestTimestamp::fromPersistedValue(
                    $candle->price_date->format('Y-m-d H:i:s'),
                    'backtest observation date',
                )->getOrElseThrow(new LogicException('A valid candle timestamp was expected.')),
                $priceSource,
                Option::some($distance),
            ));
        }
    }

    private function updateExcursionExtremes(BacktestOrderHistoryEntry $order, MarketPrice $candle): void
    {
        $isLong = $order->signal === StrategySignal::Long->value;
        $adverseQuote = $isLong ? $candle->bid_low : $candle->ask_high;
        $favorableQuote = $isLong ? $candle->bid_high : $candle->ask_low;
        $adverseFallback = $isLong ? $candle->low : $candle->high;
        $favorableFallback = $isLong ? $candle->high : $candle->low;
        $adverse = is_numeric($adverseQuote) ? $adverseQuote : $adverseFallback;
        $favorable = is_numeric($favorableQuote) ? $favorableQuote : $favorableFallback;
        if (! is_numeric($adverse) || ! is_numeric($favorable)) {
            return;
        }

        $adverse = (float) $adverse;
        $favorable = (float) $favorable;
        $timestamp = $candle->price_date->format('Y-m-d H:i:s');
        $adverseSource = is_numeric($adverseQuote)
            ? ($isLong ? 'bid_low' : 'ask_high')
            : ($isLong ? 'low' : 'high');
        $favorableSource = is_numeric($favorableQuote)
            ? ($isLong ? 'bid_high' : 'ask_low')
            : ($isLong ? 'high' : 'low');
        $previousAdverse = $order->adverseExtreme->getOrNull();
        $isMoreAdverse = $previousAdverse === null || ($isLong
            ? $adverse < $previousAdverse->price
            : $adverse > $previousAdverse->price);
        if ($isMoreAdverse) {
            $priceSource = StressTestPriceSource::tryFrom($adverseSource);
            if ($priceSource === null) {
                throw new UnexpectedValueException("Unsupported backtest price source: {$adverseSource}.");
            }
            $order->adverseExtreme = Option::some(new BacktestPriceObservation(
                $adverse,
                StressTestTimestamp::fromPersistedValue($timestamp, 'backtest observation date')
                    ->getOrElseThrow(new LogicException('A valid candle timestamp was expected.')),
                $priceSource,
                Option::none(),
            ));
        }

        $previousFavorable = $order->favorableExtreme->getOrNull();
        $isMoreFavorable = $previousFavorable === null || ($isLong
            ? $favorable > $previousFavorable->price
            : $favorable < $previousFavorable->price);
        if ($isMoreFavorable) {
            $priceSource = StressTestPriceSource::tryFrom($favorableSource);
            if ($priceSource === null) {
                throw new UnexpectedValueException("Unsupported backtest price source: {$favorableSource}.");
            }
            $order->favorableExtreme = Option::some(new BacktestPriceObservation(
                $favorable,
                StressTestTimestamp::fromPersistedValue($timestamp, 'backtest observation date')
                    ->getOrElseThrow(new LogicException('A valid candle timestamp was expected.')),
                $priceSource,
                Option::none(),
            ));
        }
    }

    private function getPriceExitReason(BacktestOrderHistoryEntry $order, MarketPrice $candle): ?string
    {
        $isLong = $order->signal === StrategySignal::Long->value;
        $point = $this->observedIntrabarPrice($candle, $isLong ? 'bid' : 'ask')->first()->getOrNull();
        if ($point === null) {
            return null;
        }

        if ($isLong ? $point <= $order->stopLoss : $point >= $order->stopLoss) {
            return 'stop_loss';
        }

        if ($isLong ? $point >= $order->takeProfit : $point <= $order->takeProfit) {
            return 'take_profit';
        }

        return null;
    }

    /**
     * @return Pair<Option<float>, string>
     */
    private function closePrice(BacktestOrderHistoryEntry $order, MarketPrice $candle, string $reason): Pair
    {
        if ($reason === 'stop_loss') {
            return Pair::of(Option::some($order->stopLoss), 'stop_loss');
        }

        if ($reason === 'take_profit') {
            return Pair::of(Option::some($order->takeProfit), 'take_profit');
        }

        return $this->marketOpenPrice($order, $candle);
    }

    /**
     * @return Pair<Option<float>, string>
     */
    private function marketOpenPrice(BacktestOrderHistoryEntry $order, MarketPrice $candle): Pair
    {
        $isLong = $order->signal === StrategySignal::Long->value;
        $observation = $this->observedIntrabarPrice($candle, $isLong ? 'bid' : 'ask');

        return Pair::of($observation->first(), $observation->second());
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
        $observation = $this->observedIntrabarPrice($candle, $quoteSide);
        $price = $observation->first()->getOrNull();
        if ($price === null) {
            throw new UnexpectedValueException("Cannot open an order because the intrabar point has no usable {$quoteSide} or midpoint price.");
        }

        return Pair::of($price, $observation->second());
    }

    /** @return Pair<Option<float>, string> */
    private function observedIntrabarPrice(MarketPrice $candle, string $quoteSide): Pair
    {
        $suffix = match ($candle->intrabar_phase ?? null) {
            'open' => 'open',
            'low' => 'low',
            'mid_low' => 'mid_low',
            'midpoint' => 'midpoint',
            'mid_high' => 'mid_high',
            'high' => 'high',
            'close' => 'close',
            default => 'close',
        };
        $quoteField = $quoteSide.'_'.$suffix;
        $quote = $candle->{$quoteField};
        if (is_numeric($quote) && is_finite((float) $quote)) {
            return Pair::of(Option::some((float) $quote), $quoteField);
        }

        $generic = $candle->{$suffix};

        return Pair::of(
            is_numeric($generic) && is_finite((float) $generic) ? Option::some((float) $generic) : Option::none(),
            $suffix,
        );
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
