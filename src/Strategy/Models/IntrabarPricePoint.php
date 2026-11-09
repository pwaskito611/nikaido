<?php

declare(strict_types=1);

namespace Nikaido\Strategy\Models;

use DateTimeImmutable;
use InvalidArgumentException;
use Nikaido\Strategy\Enums\IntrabarPhase;

final readonly class IntrabarPricePoint
{
    public float $currentPrice;

    public function __construct(
        public DateTimeImmutable $timestamp,
        public IntrabarPhase $phase,
        public float $mid,
        public ?float $bid,
        public ?float $ask,
        public ?float $volume,
        public ?float $cumulativeVolume,
        public ?string $volumeType,
        public float $open,
        public float $high,
        public float $low,
        public bool $isNewOpened,
    ) {
        $this->currentPrice = $mid;

        foreach (array_filter([$mid, $bid, $ask, $volume, $cumulativeVolume], static fn (?float $value): bool => $value !== null) as $value) {
            if (! is_finite($value)) {
                throw new InvalidArgumentException('Intrabar prices and volume must be finite.');
            }
        }
        foreach ([$open, $high, $low] as $price) {
            if (! is_finite($price)) {
                throw new InvalidArgumentException('Current-bar OHLC prices must be finite.');
            }
        }
        if ($high < $low || $mid < $low || $mid > $high) {
            throw new InvalidArgumentException('Current-bar high and low must contain its current price.');
        }
        if ($isNewOpened !== ($phase === IntrabarPhase::Open)) {
            throw new InvalidArgumentException('A current bar is new only during its open phase.');
        }
        if (($volume !== null && $volume < 0) || ($cumulativeVolume !== null && $cumulativeVolume < 0)) {
            throw new InvalidArgumentException('Intrabar volume cannot be negative.');
        }
    }
}
