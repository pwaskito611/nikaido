<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Process;

use App\Feature\Backtest\Data\IntrabarSimulationEvent;
use App\Feature\MarketPrice\Model\MarketPrice;
use DateTimeImmutable;
use Exact\Collection\Vec;
use Generator;
use Nikaido\Strategy\Enums\IntrabarPhase;
use Nikaido\Strategy\Models\IntrabarPricePoint;
use Nikaido\Strategy\Models\StrategyMarketEvent;
use UnexpectedValueException;

class BuildIntrabarSimulationEventsProcess
{
    /**
     * @param  Vec<MarketPrice>  $candles
     * @return Generator<int, IntrabarSimulationEvent>
     */
    public function execute(Vec $candles): Generator
    {
        $previousCandles = Vec::empty();

        foreach ($candles as $candle) {
            $open = $this->requiredPrice($candle, 'open');
            $close = $this->requiredPrice($candle, 'close');
            $low = min($this->ohlcPrice($candle, 'low') ?? min($open, $close), $open, $close);
            $high = max($this->ohlcPrice($candle, 'high') ?? max($open, $close), $open, $close);
            $midpoint = ($low + $high) / 2;
            $midLow = ($low + $midpoint) / 2;
            $midHigh = ($midpoint + $high) / 2;
            $phases = $close < $open
                ? [IntrabarPhase::Open, IntrabarPhase::High, IntrabarPhase::MidHigh, IntrabarPhase::Midpoint, IntrabarPhase::MidLow, IntrabarPhase::Low, IntrabarPhase::Close]
                : [IntrabarPhase::Open, IntrabarPhase::Low, IntrabarPhase::MidLow, IntrabarPhase::Midpoint, IntrabarPhase::MidHigh, IntrabarPhase::High, IntrabarPhase::Close];
            $averageSpread = $this->averageSpread($candle);
            $totalVolume = $this->volume($candle);
            $volumePerPoint = $totalVolume === null ? null : $totalVolume / count($phases);
            $cumulativeVolume = $totalVolume === null ? null : 0.0;
            $observedHigh = $open;
            $observedLow = $open;

            foreach ($phases as $phase) {
                $referencePrice = $this->referencePrice($phase, $open, $high, $low, $close, $midpoint, $midLow, $midHigh);
                $bid = $this->quotePrice($candle, 'bid', $phase);
                $ask = $this->quotePrice($candle, 'ask', $phase);
                [$bid, $ask] = $this->completeQuote($bid, $ask, $referencePrice, $averageSpread);
                $mid = $bid !== null && $ask !== null
                    ? ($bid + $ask) / 2
                    : $referencePrice;
                $observedHigh = max($observedHigh, $mid);
                $observedLow = min($observedLow, $mid);
                $cumulativeVolume = $cumulativeVolume === null || $volumePerPoint === null
                    ? null
                    : $cumulativeVolume + $volumePerPoint;
                $point = new IntrabarPricePoint(
                    DateTimeImmutable::createFromInterface($candle->price_date),
                    $phase,
                    $mid,
                    $bid,
                    $ask,
                    $volumePerPoint,
                    $cumulativeVolume,
                    $candle->volume_type,
                    $open,
                    $observedHigh,
                    $observedLow,
                    $phase === IntrabarPhase::Open,
                );
                $strategyEvent = new StrategyMarketEvent($previousCandles, $point);
                $executionCandle = $this->executionCandle($candle, $point, $high, $low);

                yield new IntrabarSimulationEvent($candle, $executionCandle, $strategyEvent);
            }

            $previousCandles = $previousCandles->append($candle);
        }
    }

    private function requiredPrice(MarketPrice $candle, string $field): float
    {
        $price = $this->ohlcPrice($candle, $field);
        if ($price === null) {
            throw new UnexpectedValueException("Intrabar simulation requires a finite {$field} or quote price.");
        }

        return $price;
    }

    private function ohlcPrice(MarketPrice $candle, string $field): ?float
    {
        $value = $candle->{$field};
        if (is_numeric($value) && is_finite((float) $value)) {
            return (float) $value;
        }

        $bid = $candle->{'bid_'.$field};
        $ask = $candle->{'ask_'.$field};
        $bid = is_numeric($bid) && is_finite((float) $bid) ? (float) $bid : null;
        $ask = is_numeric($ask) && is_finite((float) $ask) ? (float) $ask : null;

        return $bid !== null && $ask !== null
            ? ($bid + $ask) / 2
            : ($bid ?? $ask);
    }

    private function volume(MarketPrice $candle): ?float
    {
        if ($candle->volume === null) {
            return null;
        }
        if (! is_numeric($candle->volume) || ! is_finite((float) $candle->volume) || (float) $candle->volume < 0) {
            throw new UnexpectedValueException('Intrabar simulation requires finite, non-negative candle volume.');
        }

        return (float) $candle->volume;
    }

    private function averageSpread(MarketPrice $candle): ?float
    {
        $spreads = [];
        foreach (['open', 'high', 'low', 'close'] as $phase) {
            $bid = $candle->{'bid_'.$phase};
            $ask = $candle->{'ask_'.$phase};
            if (is_numeric($bid) && is_numeric($ask) && (float) $ask >= (float) $bid) {
                $spreads[] = (float) $ask - (float) $bid;
            }
        }

        return $spreads === [] ? null : array_sum($spreads) / count($spreads);
    }

    private function referencePrice(
        IntrabarPhase $phase,
        float $open,
        float $high,
        float $low,
        float $close,
        float $midpoint,
        float $midLow,
        float $midHigh,
    ): float {
        return match ($phase) {
            IntrabarPhase::Open => $open,
            IntrabarPhase::Low => $low,
            IntrabarPhase::MidLow => $midLow,
            IntrabarPhase::Midpoint => $midpoint,
            IntrabarPhase::MidHigh => $midHigh,
            IntrabarPhase::High => $high,
            IntrabarPhase::Close => $close,
        };
    }

    private function quotePrice(MarketPrice $candle, string $side, IntrabarPhase $phase): ?float
    {
        $field = match ($phase) {
            IntrabarPhase::Open => $side.'_open',
            IntrabarPhase::Low => $side.'_low',
            IntrabarPhase::MidLow, IntrabarPhase::Midpoint, IntrabarPhase::MidHigh => null,
            IntrabarPhase::High => $side.'_high',
            IntrabarPhase::Close => $side.'_close',
        };
        if (in_array($phase, [IntrabarPhase::MidLow, IntrabarPhase::Midpoint, IntrabarPhase::MidHigh], true)) {
            $low = $candle->{$side.'_low'};
            $high = $candle->{$side.'_high'};
            if (! is_numeric($low) || ! is_numeric($high)) {
                return null;
            }
            $midpoint = ((float) $low + (float) $high) / 2;

            return match ($phase) {
                IntrabarPhase::MidLow => ((float) $low + $midpoint) / 2,
                IntrabarPhase::Midpoint => $midpoint,
                IntrabarPhase::MidHigh => ($midpoint + (float) $high) / 2,
                default => null,
            };
        }

        $value = $candle->{$field};

        return is_numeric($value) && is_finite((float) $value) ? (float) $value : null;
    }

    /** @return array{?float, ?float} */
    private function completeQuote(?float $bid, ?float $ask, float $referencePrice, ?float $averageSpread): array
    {
        if ($averageSpread === null || $averageSpread <= 0) {
            return [$bid, $ask];
        }
        if ($bid === null && $ask === null && $averageSpread !== null) {
            return [$referencePrice - $averageSpread / 2, $referencePrice + $averageSpread / 2];
        }
        if ($bid === null && $ask !== null && $averageSpread !== null) {
            $bid = $ask - $averageSpread;
        }
        if ($ask === null && $bid !== null && $averageSpread !== null) {
            $ask = $bid + $averageSpread;
        }

        return [$bid, $ask];
    }

    private function executionCandle(
        MarketPrice $source,
        IntrabarPricePoint $point,
        float $sourceHigh,
        float $sourceLow,
    ): MarketPrice {
        $attributes = array_replace($source->getAttributes(), [
            'open' => $point->mid,
            'high' => $point->mid,
            'low' => $point->mid,
            'close' => $point->mid,
            'mid_low' => $point->mid,
            'midpoint' => $point->mid,
            'mid_high' => $point->mid,
            'source_high' => $sourceHigh,
            'source_low' => $sourceLow,
            'bid_open' => $point->bid,
            'bid_high' => $point->bid,
            'bid_low' => $point->bid,
            'bid_close' => $point->bid,
            'bid_mid_low' => $point->bid,
            'bid_midpoint' => $point->bid,
            'bid_mid_high' => $point->bid,
            'ask_open' => $point->ask,
            'ask_high' => $point->ask,
            'ask_low' => $point->ask,
            'ask_close' => $point->ask,
            'ask_mid_low' => $point->ask,
            'ask_midpoint' => $point->ask,
            'ask_mid_high' => $point->ask,
            'volume' => $point->volume,
            'intrabar_phase' => $point->phase->value,
        ]);
        $candle = new MarketPrice;
        $candle->setRawAttributes($attributes, true);

        return $candle;
    }
}
