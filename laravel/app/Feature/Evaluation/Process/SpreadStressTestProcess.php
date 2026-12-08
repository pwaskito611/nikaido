<?php

declare(strict_types=1);

namespace App\Feature\Evaluation\Process;

use App\Feature\Evaluation\Data\Analysis\BacktestAnalysisInput;
use App\Feature\Evaluation\Data\SpreadStressTestResult;
use App\Feature\Evaluation\Data\SpreadStressTestTradeResult;
use App\Platform\Native\NativeEngine;
use Exact\Collection\Vec;
use InvalidArgumentException;
use Nikaido\Strategy\Enums\StrategySignal;
use UnexpectedValueException;

final class SpreadStressTestProcess
{
    public function __construct(
        private readonly ?NativeEngine $native = null,
    ) {}

    /**
     * @param  array<string, mixed>  $result
     */
    public function executePersisted(
        array $result,
        float $additionPips,
        bool $synthetic,
    ): SpreadStressTestResult {
        $nativeResult = ($this->native ?? new NativeEngine)->evaluate('persisted_spread_stress', [
            'result_json' => json_encode(
                ['result' => $result],
                JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION,
            ),
            'addition_pips' => $additionPips,
            'synthetic' => $synthetic,
            'output_capacity_limit' => 32 * 1024 * 1024,
        ]);

        return $this->mapNativeResult($nativeResult);
    }

    /**
     * @param  array<string, mixed>  $result
     */
    public function executeSessionResult(
        array $result,
        float $additionPips,
        bool $synthetic,
    ): SpreadStressTestResult {
        $nativeResult = ($this->native ?? new NativeEngine)->evaluate('persisted_spread_stress', [
            'result_json' => json_encode(
                ['result' => $result],
                JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION,
            ),
            'addition_pips' => $additionPips,
            'synthetic' => $synthetic,
            'output_capacity_limit' => 8 * 1024 * 1024,
        ]);

        return $this->mapNativeResult($nativeResult);
    }

    /**
     * @param  array<string, mixed>  $result
     */
    private function mapNativeResult(array $result): SpreadStressTestResult
    {
        if (! is_array($result['trades'] ?? null)) {
            throw new UnexpectedValueException('Native spread stress returned invalid trade details.');
        }
        $trades = Vec::empty();
        foreach ($result['trades'] as $trade) {
            if (! is_array($trade)) {
                throw new UnexpectedValueException('Native spread stress returned an invalid trade.');
            }
            $trades = $trades->append(new SpreadStressTestTradeResult(
                orderId: (int) $trade['order_id'],
                pair: $trade['pair'] === null ? null : (string) $trade['pair'],
                entrySpreadPips: $trade['entry_spread_pips'] === null ? null : (float) $trade['entry_spread_pips'],
                minimumSpreadPips: $trade['minimum_spread_pips'] === null ? null : (float) $trade['minimum_spread_pips'],
                maximumSpreadPips: $trade['maximum_spread_pips'] === null ? null : (float) $trade['maximum_spread_pips'],
                scenarioMinimumSpreadPips: $trade['scenario_minimum_spread_pips'] === null ? null : (float) $trade['scenario_minimum_spread_pips'],
                scenarioMaximumSpreadPips: $trade['scenario_maximum_spread_pips'] === null ? null : (float) $trade['scenario_maximum_spread_pips'],
                additionalEntryCost: (float) $trade['additional_entry_cost'],
                additionalExitCost: (float) $trade['additional_exit_cost'],
                stopLossTouched: (bool) $trade['stop_loss_touched'],
                stopLossTriggeredBySpread: (bool) $trade['stop_loss_triggered_by_spread'],
                baselineProfitLoss: $trade['baseline_profit_loss'] === null ? null : (float) $trade['baseline_profit_loss'],
                scenarioProfitLoss: $trade['scenario_profit_loss'] === null ? null : (float) $trade['scenario_profit_loss'],
                synthetic: (bool) $trade['synthetic'],
            ));
        }

        return new SpreadStressTestResult(
            additionPips: (float) $result['addition_pips'],
            synthetic: (bool) $result['synthetic'],
            tradesWithObservedSpread: (int) $result['trades_with_observed_spread'],
            additionalEntryCost: (float) $result['additional_entry_cost'],
            additionalExitCost: (float) $result['additional_exit_cost'],
            baselineNetProfitLoss: (float) $result['baseline_net_profit_loss'],
            scenarioNetProfitLoss: (float) $result['scenario_net_profit_loss'],
            stopLossTouchedCount: (int) $result['stop_loss_touched_count'],
            stopLossTriggeredBySpreadCount: (int) $result['stop_loss_triggered_by_spread_count'],
            trades: $trades,
        );
    }

    public function execute(
        BacktestAnalysisInput $input,
        float $additionPips,
        bool $synthetic,
        ?float $customPipSize = null,
    ): SpreadStressTestResult {
        if (! is_finite($additionPips) || $additionPips < 0) {
            throw new InvalidArgumentException('Spread addition must be a non-negative finite pip value.');
        }
        if ($customPipSize !== null && (! is_finite($customPipSize) || $customPipSize <= 0)) {
            throw new InvalidArgumentException('Custom spread pip size must be a positive finite value.');
        }

        $eventsByPair = $this->eventsByPair($input);
        $trades = Vec::empty();
        $observedTradeCount = 0;
        $entryCosts = 0.0;
        $exitCosts = 0.0;
        $baselineNetProfitLoss = 0.0;
        $scenarioNetProfitLoss = 0.0;
        $stopLossTouchedCount = 0;
        $stopLossTriggeredBySpreadCount = 0;

        foreach ($input->orders as $order) {
            if ($order->portfolioEntryRejected) {
                continue;
            }
            $payload = $order->toPresentationArray();
            $signal = StrategySignal::tryFrom((string) ($payload['signal'] ?? ''));
            if (! in_array($signal, [StrategySignal::Long, StrategySignal::Short], true)) {
                continue;
            }

            $pair = is_string($payload['pair'] ?? null)
                ? $payload['pair']
                : $this->defaultPair($eventsByPair);
            $events = $pair === null ? [] : ($eventsByPair[$pair] ?? []);
            $entryDate = $this->entryDate($payload);
            $closeDate = is_string($payload['close_date'] ?? null) ? $payload['close_date'] : null;
            [$startIndex, $endIndex] = $this->activeEventRange($events, $payload, $entryDate, $closeDate, $signal);
            $hasSpreadSummary = is_bool($payload['has_observed_spread'] ?? null);
            $activeSpreads = $hasSpreadSummary
                ? []
                : $this->activeSpreads($events, $startIndex, $endIndex);
            $entrySpread = $hasSpreadSummary
                ? $this->optionalOrderValue($payload, 'entry_spread')
                : $this->entrySpread($events, $payload, $entryDate);
            $hasObservedSpread = $hasSpreadSummary
                ? $payload['has_observed_spread']
                : ($activeSpreads !== [] || $entrySpread !== null);

            if ($hasObservedSpread) {
                $observedTradeCount++;
            } elseif (! $synthetic) {
                continue;
            }

            $pairPipSize = $this->pipSize($pair, $customPipSize);
            $spreadAddition = $additionPips * $pairPipSize;
            $entrySpread ??= $synthetic ? 0.0 : null;
            $minimumSpread = $hasSpreadSummary
                ? $this->optionalOrderValue($payload, 'minimum_spread')
                : ($activeSpreads === [] ? null : min($activeSpreads));
            $maximumSpread = $hasSpreadSummary
                ? $this->optionalOrderValue($payload, 'maximum_spread')
                : ($activeSpreads === [] ? null : max($activeSpreads));
            $minimumSpread ??= $synthetic ? 0.0 : null;
            $maximumSpread ??= $synthetic ? 0.0 : null;

            $positionSize = $this->finiteOrderValue($payload, 'position_size', 0.0);
            $closedSize = $this->finiteOrderValue($payload, 'closed_position_size', 0.0);
            $remainingSize = $this->finiteOrderValue($payload, 'remaining_position_size', 0.0);
            $pnlMultiplier = $this->finiteOrderValue($payload, 'pnl_multiplier', 1.0);
            $entryPrice = $this->finiteOrderValue($payload, 'entry_price', 0.0);
            $stopLoss = $this->finiteOrderValue($payload, 'stop_loss', 0.0);
            $baselinePnl = $this->optionalOrderValue($payload, 'realized_profit_loss')
                ?? $this->optionalOrderValue($payload, 'profit_loss');
            $additionalEntryCost = $spreadAddition / 2 * $positionSize * $pnlMultiplier;
            $stopLossTouched = $this->spreadTouchesStopLoss($payload, $signal, $spreadAddition);
            $stopLossTriggeredBySpread = $stopLossTouched
                && ($payload['close_reason'] ?? null) !== 'stop_loss'
                && $spreadAddition > 0;
            $scenarioExitSize = $stopLossTriggeredBySpread
                ? $closedSize + $remainingSize
                : $closedSize;
            $additionalExitCost = $spreadAddition / 2 * $scenarioExitSize * $pnlMultiplier;
            $scenarioPnl = $baselinePnl;

            if ($scenarioPnl !== null) {
                $scenarioPnl -= $additionalEntryCost + $additionalExitCost;
                if ($stopLossTriggeredBySpread) {
                    $direction = $signal === StrategySignal::Long ? 1.0 : -1.0;
                    $baselineClosePrice = $this->optionalOrderValue($payload, 'close_price');
                    $priceChange = $baselineClosePrice === null
                        ? $direction * ($stopLoss - $entryPrice)
                        : $direction * ($stopLoss - $baselineClosePrice);
                    $scenarioPnl += $priceChange
                        * ($closedSize > 0 ? $closedSize : $remainingSize)
                        * $pnlMultiplier;
                }
            } elseif ($additionalEntryCost > 0 || $additionalExitCost > 0 || $stopLossTriggeredBySpread) {
                $scenarioPnl = -$additionalEntryCost - $additionalExitCost;
                if ($stopLossTriggeredBySpread) {
                    $direction = $signal === StrategySignal::Long ? 1.0 : -1.0;
                    $scenarioPnl += $direction * ($stopLoss - $entryPrice) * $remainingSize * $pnlMultiplier;
                }
            }

            $baselineNetProfitLoss += $baselinePnl ?? 0.0;
            $scenarioNetProfitLoss += $scenarioPnl ?? 0.0;
            $entryCosts += $additionalEntryCost;
            $exitCosts += $additionalExitCost;
            $stopLossTouchedCount += (int) $stopLossTouched;
            $stopLossTriggeredBySpreadCount += (int) $stopLossTriggeredBySpread;
            $trades = $trades->append(new SpreadStressTestTradeResult(
                orderId: is_numeric($payload['id'] ?? null) ? (int) $payload['id'] : 0,
                pair: $pair,
                entrySpreadPips: $entrySpread === null ? null : $entrySpread / $pairPipSize,
                minimumSpreadPips: $minimumSpread === null ? null : $minimumSpread / $pairPipSize,
                maximumSpreadPips: $maximumSpread === null ? null : $maximumSpread / $pairPipSize,
                scenarioMinimumSpreadPips: $minimumSpread === null ? null : ($minimumSpread + $spreadAddition) / $pairPipSize,
                scenarioMaximumSpreadPips: $maximumSpread === null ? null : ($maximumSpread + $spreadAddition) / $pairPipSize,
                additionalEntryCost: $additionalEntryCost,
                additionalExitCost: $additionalExitCost,
                stopLossTouched: $stopLossTouched,
                stopLossTriggeredBySpread: $stopLossTriggeredBySpread,
                baselineProfitLoss: $baselinePnl,
                scenarioProfitLoss: $scenarioPnl,
                synthetic: $synthetic && ! $hasObservedSpread,
            ));
        }

        if ($observedTradeCount === 0 && ! $synthetic) {
            throw new UnexpectedValueException('Bid/ask spread observations are unavailable; enable synthetic spread to run this evaluation.');
        }

        return new SpreadStressTestResult(
            additionPips: $additionPips,
            synthetic: $synthetic,
            tradesWithObservedSpread: $observedTradeCount,
            additionalEntryCost: $entryCosts,
            additionalExitCost: $exitCosts,
            baselineNetProfitLoss: $baselineNetProfitLoss,
            scenarioNetProfitLoss: $scenarioNetProfitLoss,
            stopLossTouchedCount: $stopLossTouchedCount,
            stopLossTriggeredBySpreadCount: $stopLossTriggeredBySpreadCount,
            trades: $trades,
        );
    }

    /**
     * @return array<string, list<array{date: string, phase: ?string, bid: ?float, ask: ?float, spread: ?float}>>
     */
    private function eventsByPair(BacktestAnalysisInput $input): array
    {
        $events = [];
        foreach ($input->decisions as $decision) {
            if ($decision->pair === null) {
                continue;
            }
            $spread = $decision->bid !== null && $decision->ask !== null && $decision->ask >= $decision->bid
                ? $decision->ask - $decision->bid
                : null;
            $events[$decision->pair][] = [
                'date' => $decision->timestamp->toPersistedValue(),
                'phase' => $decision->phase,
                'bid' => $decision->bid,
                'ask' => $decision->ask,
                'spread' => $spread,
            ];
        }

        return $events;
    }

    /** @param list<array{date: string, phase: ?string, bid: ?float, ask: ?float, spread: ?float}> $events */
    private function entryDate(array $order): ?string
    {
        $fills = $order['entry_fills'] ?? [];
        if (is_array($fills) && isset($fills[0]['date']) && is_string($fills[0]['date'])) {
            return $fills[0]['date'];
        }

        return is_string($order['open_date'] ?? null) ? $order['open_date'] : null;
    }

    /** @param list<array{date: string, phase: ?string, bid: ?float, ask: ?float, spread: ?float}> $events */
    private function entrySpread(array $events, array $order, ?string $entryDate): ?float
    {
        if ($entryDate === null) {
            return null;
        }
        $fills = $order['entry_fills'] ?? [];
        $weightedSpread = 0.0;
        $filledQuantity = 0.0;
        if (is_array($fills)) {
            foreach ($fills as $fill) {
                if (! is_array($fill)
                    || ! is_string($fill['date'] ?? null)
                    || ! is_numeric($fill['quantity'] ?? null)
                    || ! is_string($fill['source'] ?? null)) {
                    continue;
                }
                $spread = $this->observedSpreadAt(
                    $events,
                    $fill['date'],
                    $this->phaseFromSource($fill['source']),
                );
                if ($spread === null || (float) $fill['quantity'] <= 0) {
                    continue;
                }
                $weightedSpread += $spread * (float) $fill['quantity'];
                $filledQuantity += (float) $fill['quantity'];
            }
        }

        if ($filledQuantity > 0) {
            return $weightedSpread / $filledQuantity;
        }

        $source = is_string($order['entry_price_source'] ?? null) ? $order['entry_price_source'] : null;

        return $this->observedSpreadAt($events, $entryDate, $source === null ? null : $this->phaseFromSource($source));
    }

    /** @param list<array{date: string, phase: ?string, bid: ?float, ask: ?float, spread: ?float}> $events */
    private function observedSpreadAt(array $events, string $date, ?string $phase): ?float
    {
        foreach ($events as $event) {
            if ($event['date'] === $date
                && ($phase === null || $event['phase'] === $phase)
                && $event['spread'] !== null) {
                return $event['spread'];
            }
        }

        return null;
    }

    /** @param list<array{date: string, phase: ?string, bid: ?float, ask: ?float, spread: ?float}> $events
     * @return list<float>
     */
    private function activeSpreads(array $events, ?int $startIndex, ?int $endIndex): array
    {
        if ($startIndex === null || $endIndex === null || $endIndex < $startIndex) {
            return [];
        }
        $spreads = [];
        for ($index = $startIndex; $index <= $endIndex; $index++) {
            if ($events[$index]['spread'] !== null) {
                $spreads[] = $events[$index]['spread'];
            }
        }

        return $spreads;
    }

    /** @param list<array{date: string, phase: ?string, bid: ?float, ask: ?float, spread: ?float}> $events
     * @return array{?int, ?int}
     */
    private function activeEventRange(array $events, array $order, ?string $entryDate, ?string $closeDate, StrategySignal $signal): array
    {
        if ($events === [] || $entryDate === null) {
            return [null, null];
        }

        $fills = $order['entry_fills'] ?? [];
        $source = is_array($fills) && isset($fills[0]['source']) && is_string($fills[0]['source'])
            ? $fills[0]['source']
            : ($order['entry_price_source'] ?? null);
        $entryPhase = is_string($source) ? $this->phaseFromSource($source) : null;
        $startIndex = null;
        foreach ($events as $index => $event) {
            if ($event['date'] > $entryDate) {
                $startIndex = $index;

                break;
            }
            if ($event['date'] === $entryDate
                && ($entryPhase === null || $event['phase'] === $entryPhase)) {
                $startIndex = $index;

                break;
            }
        }
        if ($startIndex === null) {
            return [null, null];
        }
        $exitFills = $order['exit_fills'] ?? [];
        $lastExitFill = is_array($exitFills) && $exitFills !== [] ? $exitFills[array_key_last($exitFills)] : null;
        $endDate = $closeDate ?? $events[array_key_last($events)]['date'];
        $exitSource = is_array($lastExitFill) && is_string($lastExitFill['source'] ?? null)
            ? $lastExitFill['source']
            : null;
        $exitPhase = $closeDate !== null && $exitSource !== null ? $this->phaseFromSource($exitSource) : null;
        $endIndex = null;
        $closeReason = $order['close_reason'] ?? null;
        $isLong = $signal === StrategySignal::Long;
        foreach ($events as $index => $event) {
            if ($index < $startIndex || $event['date'] < $entryDate || $event['date'] > $endDate) {
                continue;
            }
            if ($event['date'] === $endDate && $closeReason === 'stop_loss') {
                $quote = $isLong ? $event['bid'] : $event['ask'];
                $stopLoss = $this->optionalOrderValue($order, 'stop_loss');
                if ($quote !== null && $stopLoss !== null && ($isLong ? $quote <= $stopLoss : $quote >= $stopLoss)) {
                    $endIndex = $index;

                    break;
                }
            } elseif ($event['date'] === $endDate && $closeReason === 'take_profit') {
                $quote = $isLong ? $event['bid'] : $event['ask'];
                $takeProfit = $this->optionalOrderValue($order, 'take_profit');
                if ($quote !== null && $takeProfit !== null && ($isLong ? $quote >= $takeProfit : $quote <= $takeProfit)) {
                    $endIndex = $index;

                    break;
                }
            }
            if ($event['date'] === $endDate && $exitPhase !== null) {
                if ($event['phase'] === $exitPhase) {
                    $endIndex = $index;

                    break;
                }

                continue;
            }
            $endIndex = $index;
        }

        return [$startIndex, $endIndex ?? $startIndex];
    }

    private function phaseFromSource(string $source): ?string
    {
        foreach (['mid_low', 'midpoint', 'mid_high', 'open', 'low', 'high', 'close'] as $phase) {
            if ($source === $phase || str_ends_with($source, '_'.$phase)) {
                return $phase;
            }
        }

        return null;
    }

    private function spreadTouchesStopLoss(array $order, StrategySignal $signal, float $spreadAddition): bool
    {
        $extreme = $order['adverse_extreme']['price'] ?? null;
        $stopLoss = $this->optionalOrderValue($order, 'stop_loss');
        if (! is_numeric($extreme) || ! is_finite((float) $extreme) || $stopLoss === null) {
            return false;
        }
        $halfSpread = $spreadAddition / 2;

        return $signal === StrategySignal::Long
            ? (float) $extreme - $halfSpread <= $stopLoss
            : (float) $extreme + $halfSpread >= $stopLoss;
    }

    private function pipSize(?string $pair, ?float $customPipSize): float
    {
        if ($customPipSize !== null) {
            return $customPipSize;
        }
        $quote = is_string($pair) && str_contains($pair, '/') ? strtoupper(substr(strrchr($pair, '/'), 1)) : '';

        return $quote === 'JPY' ? 0.01 : 0.0001;
    }

    private function defaultPair(array $eventsByPair): ?string
    {
        return count($eventsByPair) === 1 ? array_key_first($eventsByPair) : null;
    }

    private function finiteOrderValue(array $order, string $field, float $fallback): float
    {
        $value = $order[$field] ?? $fallback;
        if (! is_numeric($value) || ! is_finite((float) $value)) {
            throw new UnexpectedValueException("Spread stress order {$field} must be finite.");
        }

        return (float) $value;
    }

    private function optionalOrderValue(array $order, string $field): ?float
    {
        $value = $order[$field] ?? null;

        return is_numeric($value) && is_finite((float) $value) ? (float) $value : null;
    }
}
