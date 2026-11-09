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
    ) {
        $this->currentPrice = $mid;

        foreach (array_filter([$mid, $bid, $ask, $volume, $cumulativeVolume], static fn (?float $value): bool => $value !== null) as $value) {
            if (! is_finite($value)) {
                throw new InvalidArgumentException('Intrabar prices and volume must be finite.');
            }
        }
        if (($volume !== null && $volume < 0) || ($cumulativeVolume !== null && $cumulativeVolume < 0)) {
            throw new InvalidArgumentException('Intrabar volume cannot be negative.');
        }
    }
}
