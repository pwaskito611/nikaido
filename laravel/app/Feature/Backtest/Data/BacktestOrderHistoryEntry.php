<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Data;

use DateTimeImmutable;
use Exact\Collection\Vec;
use Exact\Type\Option\Option;
use InvalidArgumentException;
use JsonSerializable;

class BacktestOrderHistoryEntry implements JsonSerializable
{
    /** @var Option<BacktestPriceObservation> */
    public Option $closestToStopLoss;

    /** @var Option<BacktestPriceObservation> */
    public Option $closestToTakeProfit;

    /** @var Option<BacktestPriceObservation> */
    public Option $adverseExtreme;

    /** @var Option<BacktestPriceObservation> */
    public Option $favorableExtreme;

    public ?string $closeDate = null;

    public ?string $closeReason = null;

    public ?float $closePrice = null;

    public ?float $profitLoss = null;

    public ?float $capitalAfterClose = null;

    public float $riskAmount = 0.0;

    public float $remainingEntryQuantity;

    public float $remainingPositionSize = 0.0;

    public float $closedPositionSize = 0.0;

    public float $cancelledEntryQuantity = 0.0;

    public float $cancelledExitQuantity = 0.0;

    public float $realizedProfitLoss = 0.0;

    public float $grossRealizedProfitLoss = 0.0;

    /** @var array<string, float> */
    public array $tradeCostTotals = [];

    /** @var array<string, true> */
    private array $chargedOrderCosts = [];

    /** @var list<array{quantity: float, price: float, timestamp: int}> */
    private array $entryLots = [];

    /** @var Option<string> */
    public Option $pendingExitReason;

    /** @var Option<float> */
    public Option $pendingExitRequestedQuantity;

    /** @var Vec<BacktestEntryFill> */
    public Vec $entryFills;

    /** @var Vec<BacktestExitFill> */
    public Vec $exitFills;

    public function __construct(
        public readonly int $id,
        public readonly string $signal,
        public readonly string $openDate,
        public float $entryPrice,
        public string $entryPriceSource,
        public readonly float $stopLoss,
        public readonly float $takeProfit,
        public readonly int|float|string $strategyQuantity,
        public readonly string $quantityUnit,
        public readonly float $quantityMultiplier,
        public readonly float $pnlMultiplier,
        public readonly float $requestedRiskAmount,
        public float $positionSize,
        public readonly float $requestedPositionSize,
        public readonly float $capitalAtOpen,
        public readonly ?float $requestedEntryPrice = null,
        public readonly ?string $decisionDate = null,
        public float $requestedInitialMargin = 0.0,
    ) {
        $this->remainingEntryQuantity = $requestedPositionSize;
        $this->closestToStopLoss = Option::none();
        $this->closestToTakeProfit = Option::none();
        $this->adverseExtreme = Option::none();
        $this->favorableExtreme = Option::none();
        $this->pendingExitReason = Option::none();
        $this->pendingExitRequestedQuantity = Option::none();
        $this->entryFills = Vec::empty();
        $this->exitFills = Vec::empty();
        $this->tradeCostTotals = array_fill_keys([
            'commission', 'exchange_fee', 'clearing_fee', 'regulatory_fee',
            'transaction_tax', 'borrow_fee', 'financing_fee',
        ], 0.0);
    }

    /**
     * @param  array{
     *     entryPrice: float,
     *     positionSize: float,
     *     riskAmount: float,
     *     remainingEntryQuantity: float,
     *     remainingPositionSize: float,
     *     fillRatio: float,
     *     status: string
     * }  $accounting
     */
    public function recordEntryFill(
        float $quantity,
        float $price,
        string $date,
        string $source,
        array $accounting,
    ): void {
        $requestedQuantity = $this->remainingEntryQuantity;
        $this->entryPrice = $accounting['entryPrice'];
        $this->positionSize = $accounting['positionSize'];
        $this->riskAmount = $accounting['riskAmount'];
        $this->remainingEntryQuantity = $accounting['remainingEntryQuantity'];
        $this->remainingPositionSize = $accounting['remainingPositionSize'];
        $this->entryPriceSource = $source;
        $this->entryLots[] = [
            'quantity' => $quantity,
            'price' => $price,
            'timestamp' => $this->timestamp($date),
        ];
        $this->entryFills = $this->entryFills->append(new BacktestEntryFill(
            quantity: $quantity,
            price: $price,
            date: $date,
            source: $source,
            requestedQuantity: $requestedQuantity,
            remainingQuantity: $this->remainingEntryQuantity,
            fillRatio: $accounting['fillRatio'],
            status: $accounting['status'],
        ));
    }

    /**
     * @param  array<string, float>  $tradeCosts
     * @param  array{
     *     grossProfitLoss: float,
     *     netProfitLoss: float,
     *     realizedProfitLoss: float,
     *     grossRealizedProfitLoss: float,
     *     totalCosts: float,
     *     remainingPositionSize: float,
     *     closedPositionSize: float,
     *     closePrice: float,
     *     filledQuantity: float,
     *     fillRatio: float,
     *     status: string
     * }  $accounting
     * @param  array<string, float>  $updatedTradeCostTotals
     */
    public function recordExitFill(
        float $price,
        string $date,
        string $source,
        string $reason,
        array $tradeCosts,
        array $accounting,
        array $updatedTradeCostTotals,
    ): float {
        $requestedQuantity = $this->remainingPositionSize;
        $quantity = $accounting['filledQuantity'];
        $fillProfitLoss = $accounting['grossProfitLoss'];
        $netProfitLoss = $accounting['netProfitLoss'];
        if (! is_finite($fillProfitLoss)
            || ! is_finite($netProfitLoss)
            || ! is_finite($accounting['realizedProfitLoss'])
            || ! is_finite($accounting['grossRealizedProfitLoss'])
            || ! is_finite($accounting['remainingPositionSize'])
            || ! is_finite($accounting['closedPositionSize'])
            || ! is_finite($accounting['closePrice'])) {
            throw new InvalidArgumentException('Native exit-fill accounting must be finite.');
        }
        $this->grossRealizedProfitLoss = $accounting['grossRealizedProfitLoss'];
        $this->realizedProfitLoss = $accounting['realizedProfitLoss'];
        $this->remainingPositionSize = $accounting['remainingPositionSize'];
        $this->closedPositionSize = $accounting['closedPositionSize'];
        $this->closePrice = $accounting['closePrice'];
        $this->addTradeCosts($tradeCosts, $updatedTradeCostTotals);
        $this->exitFills = $this->exitFills->append(new BacktestExitFill(
            quantity: $quantity,
            price: $price,
            date: $date,
            source: $source,
            reason: $reason,
            profitLoss: $netProfitLoss,
            capitalAfter: Option::none(),
            grossProfitLoss: $fillProfitLoss,
            tradeCosts: array_filter($tradeCosts, static fn (float $cost): bool => $cost > 0),
            requestedQuantity: $requestedQuantity,
            remainingQuantity: $this->remainingPositionSize,
            fillRatio: $accounting['fillRatio'],
            status: $accounting['status'],
        ));

        return $netProfitLoss;
    }

    /** @param array<string, float> $tradeCosts */
    public function recordEntryTradeCosts(
        array $tradeCosts,
        float $realizedProfitLoss,
        array $updatedTradeCostTotals,
    ): void {
        $this->realizedProfitLoss = $realizedProfitLoss;
        $this->addTradeCosts($tradeCosts, $updatedTradeCostTotals);
        if (array_filter($tradeCosts, static fn (float $cost): bool => $cost > 0) === []) {
            return;
        }

        $lastIndex = $this->entryFills->count() - 1;
        $fill = $this->entryFills->at($lastIndex);
        $updatedFill = new BacktestEntryFill(
            $fill->quantity,
            $fill->price,
            $fill->date,
            $fill->source,
            array_filter($tradeCosts, static fn (float $cost): bool => $cost > 0),
            $fill->requestedQuantity,
            $fill->remainingQuantity,
            $fill->fillRatio,
            $fill->status,
        );
        $this->entryFills = $this->entryFills->slice(0, $lastIndex)->concat(Vec::of($updatedFill));
    }

    public function orderCostAlreadyCharged(string $component, string $side): bool
    {
        return isset($this->chargedOrderCosts["{$component}:{$side}"]);
    }

    public function markOrderCostCharged(string $component, string $side): void
    {
        $this->chargedOrderCosts["{$component}:{$side}"] = true;
    }

    /**
     * @return list<array{quantity: float, price: float, timestamp: int}>
     */
    public function entryLots(): array
    {
        return array_values($this->entryLots);
    }

    /**
     * @param  list<array{quantity: float, price: float, timestamp: int}>  $remainingEntryLots
     */
    public function applyRemainingEntryLots(array $remainingEntryLots): void
    {
        if (! array_is_list($remainingEntryLots)
            || count($remainingEntryLots) !== count($this->entryLots)) {
            throw new InvalidArgumentException('Remaining entry lots must match the current entry fills.');
        }

        foreach (array_values($this->entryLots) as $position => $lot) {
            $remainingLot = $remainingEntryLots[$position];
            if (! is_array($remainingLot)
                || ! isset($remainingLot['quantity'], $remainingLot['price'], $remainingLot['timestamp'])
                || ! is_numeric($remainingLot['quantity'])
                || ! is_numeric($remainingLot['price'])
                || ! is_int($remainingLot['timestamp'])
                || ! is_finite((float) $remainingLot['quantity'])
                || (float) $remainingLot['quantity'] < 0
                || (float) $remainingLot['quantity'] > $lot['quantity']
                || (float) $remainingLot['price'] !== $lot['price']
                || $remainingLot['timestamp'] !== $lot['timestamp']) {
                throw new InvalidArgumentException('Native remaining entry-lot state is invalid.');
            }
        }

        $updatedLots = [];
        foreach ($remainingEntryLots as $lot) {
            if ($lot['quantity'] > 0.000000000001) {
                $updatedLots[] = $lot;
            }
        }
        $this->entryLots = $updatedLots;
    }

    /** @param array<string, float> $tradeCosts */
    private function addTradeCosts(
        array $tradeCosts,
        array $updatedTradeCostTotals,
    ): void {
        foreach ($tradeCosts as $component => $cost) {
            if (! array_key_exists($component, $this->tradeCostTotals) || ! is_finite($cost) || $cost < 0) {
                throw new InvalidArgumentException("Invalid trade cost for component {$component}.");
            }
        }

        if (array_keys($updatedTradeCostTotals) !== array_keys($this->tradeCostTotals)) {
            throw new InvalidArgumentException('Updated trade-cost totals must match the order cost components.');
        }
        foreach ($updatedTradeCostTotals as $component => $total) {
            if (! is_finite($total) || $total < 0) {
                throw new InvalidArgumentException("Invalid updated trade-cost total for component {$component}.");
            }
        }
        $this->tradeCostTotals = $updatedTradeCostTotals;
    }

    private function timestamp(string $date): int
    {
        try {
            return (new DateTimeImmutable($date))->getTimestamp();
        } catch (\Exception $exception) {
            throw new InvalidArgumentException('Trade-cost calculation requires valid fill timestamps.', previous: $exception);
        }
    }

    public function recordExitCapitalAfter(float $capital): void
    {
        $lastIndex = $this->exitFills->count() - 1;
        $updatedFill = $this->exitFills->at($lastIndex)->withCapitalAfter($capital);
        $this->exitFills = $this->exitFills->slice(0, $lastIndex)
            ->concat(Vec::of($updatedFill));
    }

    public function entryStatus(): string
    {
        $filledQuantity = max(0.0, $this->requestedPositionSize - $this->remainingEntryQuantity - $this->cancelledEntryQuantity);
        if ($this->remainingEntryQuantity > 0.000000000001) {
            return $filledQuantity > 0 ? 'partially_filled' : 'pending';
        }
        if ($this->cancelledEntryQuantity > 0.000000000001) {
            return $filledQuantity > 0 ? 'partially_filled' : 'cancelled';
        }

        return 'filled';
    }

    public function exitStatus(): string
    {
        if ($this->remainingPositionSize <= 0.000000000001 && $this->closedPositionSize > 0) {
            return 'filled';
        }
        if ($this->pendingExitReason->isSome()) {
            return $this->closedPositionSize > 0 ? 'partially_filled' : 'pending';
        }
        if ($this->cancelledExitQuantity > 0) {
            return $this->closedPositionSize > 0 ? 'partially_filled' : 'cancelled';
        }
        if ($this->closedPositionSize > 0) {
            return 'partially_filled';
        }

        return 'not_requested';
    }

    /**
     * @return array{
     *     id: int,
     *     signal: string,
     *     open_date: string,
     *     entry_order_type: string,
     *     entry_status: string,
     *     entry_requested_quantity: float,
     *     entry_filled_quantity: float,
     *     entry_remaining_quantity: float,
     *     entry_fill_ratio: float,
     *     exit_filled_quantity: float,
     *     exit_remaining_quantity: float,
     *     exit_fill_ratio: float,
     *     exit_status: string,
     *     requested_entry_price: ?float,
     *     close_date: ?string,
     *     entry_price: float,
     *     entry_price_source: string,
     *     stop_loss: float,
     *     take_profit: float,
     *     close_reason: ?string,
     *     close_price: ?float,
     *     closest_to_stop_loss: ?array{price: float, date: string, source: string, distance: float},
     *     closest_to_take_profit: ?array{price: float, date: string, source: string, distance: float},
     *     adverse_extreme: ?array{price: float, date: string, source: string},
     *     favorable_extreme: ?array{price: float, date: string, source: string},
     *     risk_amount: float,
     *     requested_risk_amount: float,
     *     requested_initial_margin: float,
     *     decision_date?: string,
     *     strategy_quantity: int|float|string,
     *     quantity_unit: string,
     *     quantity_multiplier: float,
     *     pnl_multiplier: float,
     *     position_size: float,
     *     capital_at_open: float,
     *     requested_position_size: float,
     *     remaining_entry_quantity: float,
     *     remaining_position_size: float,
     *     closed_position_size: float,
     *     cancelled_entry_quantity: float,
     *     cancelled_exit_quantity: float,
     *     entry_fills: list<array<string, mixed>>,
     *     exit_fills: list<array<string, mixed>>,
     *     trade_costs: array<string, float>,
     *     gross_realized_profit_loss: float,
     *     realized_profit_loss: float,
     *     profit_loss: ?float,
     *     capital_after_close: ?float
     * }
     */
    public function jsonSerialize(): array
    {
        return [
            'id' => $this->id,
            'signal' => $this->signal,
            'open_date' => $this->openDate,
            'entry_order_type' => $this->requestedEntryPrice === null ? 'market' : 'limit',
            'entry_status' => $this->entryStatus(),
            'entry_requested_quantity' => $this->requestedPositionSize,
            'entry_filled_quantity' => $this->positionSize,
            'entry_remaining_quantity' => $this->remainingEntryQuantity,
            'entry_fill_ratio' => $this->requestedPositionSize > 0
                ? $this->positionSize / $this->requestedPositionSize
                : 0.0,
            'exit_filled_quantity' => $this->closedPositionSize,
            'exit_remaining_quantity' => $this->remainingPositionSize,
            'exit_fill_ratio' => $this->positionSize > 0
                ? $this->closedPositionSize / $this->positionSize
                : 0.0,
            'exit_status' => $this->exitStatus(),
            'requested_entry_price' => $this->requestedEntryPrice,
            'close_date' => $this->closeDate,
            'entry_price' => $this->entryPrice,
            'entry_price_source' => $this->entryPriceSource,
            'stop_loss' => $this->stopLoss,
            'take_profit' => $this->takeProfit,
            'close_reason' => $this->closeReason,
            'close_price' => $this->closePrice,
            'closest_to_stop_loss' => $this->closestToStopLoss->map(
                static fn (BacktestPriceObservation $observation): array => $observation->toArray(),
            )->getOrNull(),
            'closest_to_take_profit' => $this->closestToTakeProfit->map(
                static fn (BacktestPriceObservation $observation): array => $observation->toArray(),
            )->getOrNull(),
            'adverse_extreme' => $this->adverseExtreme->map(
                static fn (BacktestPriceObservation $observation): array => $observation->toArray(),
            )->getOrNull(),
            'favorable_extreme' => $this->favorableExtreme->map(
                static fn (BacktestPriceObservation $observation): array => $observation->toArray(),
            )->getOrNull(),
            'risk_amount' => $this->riskAmount,
            'requested_risk_amount' => $this->requestedRiskAmount,
            'requested_initial_margin' => $this->requestedInitialMargin,
            'decision_date' => $this->decisionDate,
            'strategy_quantity' => $this->strategyQuantity,
            'quantity_unit' => $this->quantityUnit,
            'quantity_multiplier' => $this->quantityMultiplier,
            'pnl_multiplier' => $this->pnlMultiplier,
            'position_size' => $this->positionSize,
            'requested_position_size' => $this->requestedPositionSize,
            'remaining_entry_quantity' => $this->remainingEntryQuantity,
            'remaining_position_size' => $this->remainingPositionSize,
            'closed_position_size' => $this->closedPositionSize,
            'cancelled_entry_quantity' => $this->cancelledEntryQuantity,
            'cancelled_exit_quantity' => $this->cancelledExitQuantity,
            'entry_fills' => $this->entryFills
                ->map(static fn (BacktestEntryFill $fill): array => $fill->toArray())
                ->toArray(),
            'exit_fills' => $this->exitFills
                ->map(static fn (BacktestExitFill $fill): array => $fill->toArray())
                ->toArray(),
            'realized_profit_loss' => $this->realizedProfitLoss,
            'gross_realized_profit_loss' => $this->grossRealizedProfitLoss,
            'trade_costs' => $this->tradeCostTotals,
            'capital_at_open' => $this->capitalAtOpen,
            'profit_loss' => $this->profitLoss,
            'capital_after_close' => $this->capitalAfterClose,
        ];
    }
}
