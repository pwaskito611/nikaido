<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Process;

use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\Backtest\Data\BacktestDecision;
use App\Feature\Backtest\Data\BacktestEntryFill;
use App\Feature\Backtest\Data\BacktestExecutionConfiguration;
use App\Feature\Backtest\Data\BacktestExitFill;
use App\Feature\Backtest\Data\BacktestOrderHistoryEntry;
use App\Feature\Backtest\Data\BacktestPriceObservation;
use App\Feature\Backtest\Data\SpecificPairBacktestResult;
use App\Feature\Backtest\Data\StressTestPriceSource;
use App\Feature\Backtest\Data\StressTestTimestamp;
use App\Feature\MarketPairs\Data\MarketPairMarketData;
use App\Feature\MarketPairs\Data\MarketPairQuantityUnit;
use App\Feature\MarketPrice\Model\MarketPrice;
use App\Platform\Native\NativeKernel;
use Exact\Collection\Vec;
use Exact\Type\Option\Option;
use LogicException;
use Nikaido\Strategy\Enums\IntrabarPhase;
use Nikaido\Strategy\Enums\StrategySignal;
use Nikaido\Strategy\Models\CashFlowDataCollection;
use UnexpectedValueException;

class SpecificPairBacktestProcess
{
    public function __construct(
        private readonly ?NativeKernel $native = null,
    ) {}

    public function execute(
        SpecificPairTestConfig $config,
        MarketPairMarketData $marketData,
        ?CashFlowDataCollection $cashFlows = null,
    ): SpecificPairBacktestResult {
        $cashFlows ??= new CashFlowDataCollection;
        $quantityUnit = $marketData->quantityUnit->value;
        $configuredQuantityMultiplier = $marketData->contractSize;
        $nativeResult = ($this->native ?? new NativeKernel)->runBacktest(
            $marketData->candles,
            $config,
            $marketData,
            $cashFlows,
        );

        return $this->mapNativeResult(
            $nativeResult,
            $config,
            $marketData,
            $quantityUnit,
            $configuredQuantityMultiplier,
        );
    }

    public function executeDatabaseBacktest(
        SpecificPairTestConfig $config,
        int $marketPairId,
    ): SpecificPairBacktestResult {
        $native = ($this->native ?? new NativeKernel)->runDatabaseBacktest($config, $marketPairId);
        $candles = [];
        foreach ($native['candles'] as $attributes) {
            $candle = new MarketPrice;
            $candle->setRawAttributes($attributes, true);
            $candles[] = $candle;
        }

        $marketData = new MarketPairMarketData(
            candles: Vec::fromArray($candles),
            quantityUnit: MarketPairQuantityUnit::from($native['quantity_unit']),
            contractSize: (string) $native['contract_size'],
            marketPairId: $marketPairId,
        );

        return $this->mapNativeResult(
            $native['result'],
            $config,
            $marketData,
            $native['quantity_unit'],
            (string) $native['contract_size'],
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
    ): SpecificPairBacktestResult {
        $phases = IntrabarPhase::cases();
        $expectedEventCount = $marketData->candles->count() * count($phases);
        if (count($nativeResult['decisions']) !== $expectedEventCount) {
            throw new UnexpectedValueException('The native backtest returned an incomplete intrabar decision stream.');
        }

        $decisions = [];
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
                quantity: Option::from($row['has_quantity'] === 1 ? $row['quantity'] : null),
                quantityUnit: $quantityUnit,
                stopLoss: Option::from($row['has_stop_loss'] === 1 ? $row['stop_loss'] : null),
                takeProfit: Option::from($row['has_take_profit'] === 1 ? $row['take_profit'] : null),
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

            foreach ($fillsByOrder[$row['id']] ?? [] as $fill) {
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

        $cashFlowRows = [];
        foreach ($nativeResult['cashFlows'] as $row) {
            $cashFlowRows[] = [
                'event_id' => $row['event_id'],
                'event_type' => match ((int) $row['event_type']) {
                    1 => 'dividend_adjustment',
                    default => throw new UnexpectedValueException('The native backtest returned an unsupported cash-flow event type.'),
                },
                'ex_date' => $row['ex_date_timestamp_micros'] > 0
                    ? $this->nativeTimestampMicros(
                        $row['ex_date_timestamp_micros'],
                        $config->from->getTimezone(),
                    )
                    : null,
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
}
