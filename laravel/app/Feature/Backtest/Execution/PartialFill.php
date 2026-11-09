<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Execution;

use App\Platform\Native\NativeKernel;
use Gauss\Number\Number;

class PartialFill
{
    public function __construct(
        private readonly ?NativeKernel $native = null,
    ) {}

    public function quantity(Number|int|float|string $requestedQuantity, Number|int|float|string $remainingQuantity, int|float|string $fillRatio): float
    {
        return ($this->native ?? new NativeKernel)->fillQuantity(
            (float) Number::of($requestedQuantity)->value(),
            (float) Number::of($remainingQuantity)->value(),
            0.0,
            (float) Number::of($fillRatio)->value(),
            false,
        );
    }

    public function quantityFromCapacity(
        Number|int|float|string $requestedQuantity,
        Number|int|float|string $remainingQuantity,
        Number|int|float|string $executionCapacity,
    ): float {
        return ($this->native ?? new NativeKernel)->fillQuantity(
            (float) Number::of($requestedQuantity)->value(),
            (float) Number::of($remainingQuantity)->value(),
            (float) Number::of($executionCapacity)->value(),
            0.0,
            true,
        );
    }
}
