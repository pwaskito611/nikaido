<?php

declare(strict_types=1);

namespace Nikaido\Strategy;

use Exact\Collection\Vec;
use Gauss\Number\Number;
use Gauss\TimeSeries\Smoothing\MovingAverage;
use Gauss\TimeSeries\TimeSeries;
use Generator;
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
 * @return Generator<int, StrategyDecision>
 */
function main(iterable $marketEvents, StrategyExecutionContext $context): Generator
{
    $completedFast = null;
    $completedSlow = null;
    $completedCloses = Vec::empty();
    $historyInitialized = false;
    $pendingSignal = StrategySignal::None;
    $openCandleTimestamp = null;
    $lastProcessedCloseTimestamp = null;

    foreach ($marketEvents as $event) {
        if (! $event instanceof StrategyMarketEvent) {
            throw new UnexpectedValueException('Strategy input must contain StrategyMarketEvent values.');
        }
        $candleTimestamp = $event->current->timestamp->format('Y-m-d H:i:s.u');

        if (! $historyInitialized) {
            foreach ($event->previousCandles as $candle) {
                if (! is_numeric($candle->close)) {
                    throw new UnexpectedValueException('Every completed candle must have a numeric close for MA cross analysis.');
                }
                $close = (float) $candle->close;
                $completedFast = nextExponentialMovingAverage($completedFast, $close, FAST_EMA_PERIOD);
                $completedSlow = nextExponentialMovingAverage($completedSlow, $close, SLOW_EMA_PERIOD);
                $completedCloses = $completedCloses->append($close);
                if ($completedCloses->count() >= TREND_MA_PERIOD) {
                    $completedCloses = $completedCloses->tail();
                }
            }
            $historyInitialized = true;
        }

        if ($event->current->phase === IntrabarPhase::Open) {
            $openCandleTimestamp = $candleTimestamp;
            $decision = $pendingSignal === StrategySignal::None
                ? new StrategyDecision(StrategySignal::None, null, null)
                : entryDecision($event, $pendingSignal, $context);
            $pendingSignal = StrategySignal::None;
            yield $decision;

            continue;
        }

        if ($event->current->phase === IntrabarPhase::Close) {
            if (($openCandleTimestamp !== null && $openCandleTimestamp !== $candleTimestamp)
                || $lastProcessedCloseTimestamp === $candleTimestamp) {
                yield new StrategyDecision(StrategySignal::None, null, null);

                continue;
            }
            $lastProcessedCloseTimestamp = $candleTimestamp;
            $price = $event->current->mid;
            $currentFast = nextExponentialMovingAverage($completedFast, $price, FAST_EMA_PERIOD);
            $currentSlow = nextExponentialMovingAverage($completedSlow, $price, SLOW_EMA_PERIOD);
            $trendPrices = $completedCloses->append($price);

            if ($trendPrices->count() >= TREND_MA_PERIOD) {
                $trendMa = MovingAverage::smooth(TimeSeries::of($trendPrices->toArray()), TREND_MA_PERIOD, false);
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
}

function nextExponentialMovingAverage(?float $previous, float $price, int $period): float
{
    $alpha = 2 / ($period + 1);

    return $previous === null
        ? $price
        : $alpha * $price + (1 - $alpha) * $previous;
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
        ? ($event->current->ask ?? $event->current->mid)
        : ($event->current->bid ?? $event->current->mid);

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
