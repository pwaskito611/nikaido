<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Execution;

use Gauss\Number\Number;
use UnexpectedValueException;

class PartialFill
{
    public function quantity(Number|int|float|string $requestedQuantity, Number|int|float|string $remainingQuantity, int|float|string $fillRatio): float
    {
        $requested = (float) Number::of($requestedQuantity)->value();
        $remaining = (float) Number::of($remainingQuantity)->value();
        $ratio = (float) Number::of($fillRatio)->value();
        $this->assertValid($requested, $remaining, $ratio);
        $quantity = min($requested * $ratio, $remaining);
        if (! is_finite($quantity)) {
            throw new UnexpectedValueException('Partial-fill calculation overflowed.');
        }

        return $quantity;
    }

    public function quantityFromCapacity(
        Number|int|float|string $requestedQuantity,
        Number|int|float|string $remainingQuantity,
        Number|int|float|string $executionCapacity,
    ): float {
        $requested = (float) Number::of($requestedQuantity)->value();
        $remaining = (float) Number::of($remainingQuantity)->value();
        $capacity = (float) Number::of($executionCapacity)->value();
        $this->assertValid($requested, $remaining, $capacity);

        return min($capacity, $requested, $remaining);
    }

    private function assertValid(float $requested, float $remaining, float $capacityOrRatio): void
    {
        if (! is_finite($requested) || $requested < 0
            || ! is_finite($remaining) || $remaining < 0
            || ! is_finite($capacityOrRatio) || $capacityOrRatio < 0) {
            throw new UnexpectedValueException('Partial-fill quantities and ratio must be finite and non-negative.');
        }
    }
}
