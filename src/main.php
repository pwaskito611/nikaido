<?php

declare(strict_types=1);

namespace Nikaido\Strategy;

use Exact\Collection\Vec;
use Exact\Query\Query;
use Gauss\Number\Number;
use Gauss\TimeSeries\Smoothing\MovingAverage;
use Gauss\TimeSeries\TimeSeries;
use Generator;
use InvalidArgumentException;
use Nikaido\Strategy\Enums\IntrabarPhase;
use Nikaido\Strategy\Enums\StrategySignal;
use Nikaido\Strategy\Models\StrategyDecision;
use Nikaido\Strategy\Models\StrategyExecutionContext;
use Nikaido\Strategy\Models\StrategyMarketEvent;
use UnexpectedValueException;

const FAST_EMA_PERIOD = 20;
const SLOW_EMA_PERIOD = 50;
const TREND_MA_PERIOD = 200;
const TAKE_PROFIT_RISK_MULTIPLE = 2.0;

/**
 * Illustrative strategy only: replace this logic and adjust the src/ structure
 * to fit your strategy while preserving the established backtest contract.
 *
 * @param  iterable<StrategyMarketEvent>  $marketEvents  Current intrabar prices with completed candle history.
 * @param  array<string, mixed>|null  $state  Optional strategy state returned by a previous run.
 * @return Generator<int, StrategyDecision, mixed, array<string, mixed>>
 */
function main(iterable $marketEvents, StrategyExecutionContext $context, ?array $state = null): Generator
{
    $state ??= [];
    $completedClosesState = $state['completedCloses'] ?? [];
    if (! is_array($completedClosesState) || ! array_is_list($completedClosesState)) {
        throw new InvalidArgumentException('Completed strategy closes must be provided as a list.');
    }
    $completedFast = $state['completedFast'] ?? null;
    $completedSlow = $state['completedSlow'] ?? null;
    $completedCloses = Vec::fromArray($completedClosesState);
    $historyInitialized = $state['historyInitialized'] ?? false;
    $pendingSignalValue = $state['pendingSignal'] ?? StrategySignal::None->value;
    if (! is_string($pendingSignalValue) || StrategySignal::tryFrom($pendingSignalValue) === null) {
        throw new InvalidArgumentException('Pending strategy signal state is invalid.');
    }
    $pendingSignal = StrategySignal::from($pendingSignalValue);
    $openCandleTimestamp = $state['openCandleTimestamp'] ?? null;
    $lastProcessedCloseTimestamp = $state['lastProcessedCloseTimestamp'] ?? null;

    validateStrategyState($completedFast, $completedSlow, $completedCloses, $historyInitialized, $openCandleTimestamp, $lastProcessedCloseTimestamp);
    $completedFast = $completedFast === null ? null : (float) $completedFast;
    $completedSlow = $completedSlow === null ? null : (float) $completedSlow;

    foreach ($marketEvents as $event) {
        if (! $event instanceof StrategyMarketEvent) {
            throw new UnexpectedValueException('Strategy input must contain StrategyMarketEvent values.');
        }
        $candleTimestamp = $event->currentBar->timestamp->format('Y-m-d H:i:s.u');

        if (! $historyInitialized) {
            /** @var array{fast: ?float, slow: ?float, closes: Vec<float>} $history */
            $history = Query::from($event->previousCandles)->fold(
                ['fast' => $completedFast, 'slow' => $completedSlow, 'closes' => $completedCloses],
                static function (array $history, object $candle): array {
                    if (! is_numeric($candle->close) || ! is_finite((float) $candle->close)) {
                        throw new UnexpectedValueException('Every completed candle must have a finite numeric close for MA cross analysis.');
                    }
                    $close = (float) $candle->close;
                    $closes = $history['closes']->append($close);

                    return [
                        'fast' => (float) nextExponentialMovingAverage($history['fast'], $close, FAST_EMA_PERIOD)->value(),
                        'slow' => (float) nextExponentialMovingAverage($history['slow'], $close, SLOW_EMA_PERIOD)->value(),
                        'closes' => $closes->count() >= TREND_MA_PERIOD ? $closes->tail() : $closes,
                    ];
                },
            );
            $completedFast = $history['fast'];
            $completedSlow = $history['slow'];
            $completedCloses = $history['closes'];
            $historyInitialized = true;
        }

        if ($event->currentBar->isNewOpened) {
            $openCandleTimestamp = $candleTimestamp;
            $decision = $pendingSignal === StrategySignal::None
                ? new StrategyDecision(StrategySignal::None, null, null)
                : entryDecision($event, $pendingSignal, $context);
            $pendingSignal = StrategySignal::None;
            yield $decision;

            continue;
        }

        if ($event->currentBar->phase === IntrabarPhase::Close) {
            if (($openCandleTimestamp !== null && $openCandleTimestamp !== $candleTimestamp)
                || $lastProcessedCloseTimestamp === $candleTimestamp) {
                yield new StrategyDecision(StrategySignal::None, null, null);

                continue;
            }
            $lastProcessedCloseTimestamp = $candleTimestamp;
            $price = $event->currentBar->currentPrice;
            $currentFast = (float) nextExponentialMovingAverage($completedFast, $price, FAST_EMA_PERIOD)->value();
            $currentSlow = (float) nextExponentialMovingAverage($completedSlow, $price, SLOW_EMA_PERIOD)->value();
            $trendPrices = $completedCloses->append($price);

            if ($trendPrices->count() >= TREND_MA_PERIOD) {
                $trendSeries = TimeSeries::of($trendPrices->toArray())->offPrecision();
                $trendMa = MovingAverage::smooth($trendSeries, TREND_MA_PERIOD, false);
                $trendAverage = (float) $trendMa->valueAt(TREND_MA_PERIOD - 1)->value();
                $crossedUp = $completedFast !== null && $completedSlow !== null
                    && $completedFast <= $completedSlow && $currentFast > $currentSlow;
                $crossedDown = $completedFast !== null && $completedSlow !== null
                    && $completedFast >= $completedSlow && $currentFast < $currentSlow;
                $pendingSignal = $crossedUp && $price > $trendAverage
                    ? StrategySignal::Long
                    : ($crossedDown && $price < $trendAverage
                        ? StrategySignal::Short
                        : StrategySignal::None);
            } else {
                $pendingSignal = StrategySignal::None;
            }

            $completedFast = $currentFast;
            $completedSlow = $currentSlow;
            $completedCloses = $completedCloses->append($price);
            if ($completedCloses->count() >= TREND_MA_PERIOD) {
                $completedCloses = $completedCloses->tail();
            }
        }

        yield new StrategyDecision(StrategySignal::None, null, null);
    }

    return [
        'completedFast' => $completedFast,
        'completedSlow' => $completedSlow,
        'completedCloses' => $completedCloses->toArray(),
        'historyInitialized' => $historyInitialized,
        'pendingSignal' => $pendingSignal->value,
        'openCandleTimestamp' => $openCandleTimestamp,
        'lastProcessedCloseTimestamp' => $lastProcessedCloseTimestamp,
    ];
}

function validateStrategyState(
    mixed $completedFast,
    mixed $completedSlow,
    Vec $completedCloses,
    mixed $historyInitialized,
    mixed $openCandleTimestamp,
    mixed $lastProcessedCloseTimestamp,
): void {
    foreach ([$completedFast, $completedSlow] as $average) {
        if ($average !== null && (! is_numeric($average) || ! is_finite((float) $average))) {
            throw new InvalidArgumentException('Strategy EMA state must be finite when present.');
        }
    }
    foreach ($completedCloses as $close) {
        if (! is_numeric($close) || ! is_finite((float) $close)) {
            throw new InvalidArgumentException('Completed strategy closes must be finite numbers.');
        }
    }
    if (! is_bool($historyInitialized)) {
        throw new InvalidArgumentException('Strategy history state must be a boolean.');
    }
    foreach ([$openCandleTimestamp, $lastProcessedCloseTimestamp] as $timestamp) {
        if ($timestamp !== null && ! is_string($timestamp)) {
            throw new InvalidArgumentException('Strategy timestamp state must be a string when present.');
        }
    }
}

function nextExponentialMovingAverage(?float $previous, float $price, int $period): Number
{
    $currentPrice = Number::of($price)->offPrecision();
    if ($previous === null) {
        return $currentPrice;
    }

    $previousAverage = Number::of($previous)->offPrecision();
    $alpha = Number::of(2)->offPrecision()->div($period + 1);
    $oneMinusAlpha = Number::of(1)->offPrecision()->sub($alpha);

    return $alpha->mul($currentPrice)->add($oneMinusAlpha->mul($previousAverage));
}

function entryDecision(
    StrategyMarketEvent $event,
    StrategySignal $signal,
    StrategyExecutionContext $context,
): StrategyDecision {
    if ($event->previousCandles->isEmpty()) {
        return new StrategyDecision(StrategySignal::None, null, null);
    }

    $previousCandle = $event->previousCandles->at($event->previousCandles->count() - 1);
    $quoteStopLoss = $signal === StrategySignal::Long ? $previousCandle->bid_low : $previousCandle->ask_high;
    $fallbackStopLoss = $signal === StrategySignal::Long ? $previousCandle->low : $previousCandle->high;
    $stopLoss = is_numeric($quoteStopLoss) ? $quoteStopLoss : $fallbackStopLoss;
    $entry = $signal === StrategySignal::Long
        ? ($event->currentBar->ask ?? $event->currentBar->currentPrice)
        : ($event->currentBar->bid ?? $event->currentBar->currentPrice);

    if (! is_numeric($stopLoss) || ! is_numeric($entry)
        || ! is_finite((float) $stopLoss) || ! is_finite((float) $entry)) {
        return new StrategyDecision(StrategySignal::None, null, null);
    }

    $entryPrice = Number::of((string) $entry);
    $stopLossPrice = Number::of((string) $stopLoss);
    $isLong = $signal === StrategySignal::Long;
    $riskDistance = $entryPrice->sub($stopLossPrice)->abs();

    if ($riskDistance->compare(0) <= 0
        || ($isLong && $stopLossPrice->compare($entryPrice) >= 0)
        || (! $isLong && $stopLossPrice->compare($entryPrice) <= 0)) {
        return new StrategyDecision(StrategySignal::None, null, null);
    }

    if (! is_finite($context->currentCapital) || $context->currentCapital <= 0) {
        return new StrategyDecision(StrategySignal::None, null, null);
    }

    $riskMultiplier = Number::of((string) $context->pnlPerPriceUnit);
    $riskBudget = Number::of((string) $context->currentCapital)->mul('0.01');
    $quantityNumber = $riskBudget
        ->div($riskDistance->mul($riskMultiplier))
        ->value();
    $quantity = (float) $quantityNumber;
    $takeProfitDistance = $riskDistance->mul(TAKE_PROFIT_RISK_MULTIPLE);
    $takeProfitPrice = $isLong
        ? $entryPrice->add($takeProfitDistance)
        : $entryPrice->sub($takeProfitDistance);
    $takeProfit = (float) $takeProfitPrice->value();

    if (! is_finite($quantity) || $quantity <= 0) {
        return new StrategyDecision(StrategySignal::None, null, null);
    }

    return new StrategyDecision($signal, (float) $stopLossPrice->value(), $takeProfit, $quantity);
}
