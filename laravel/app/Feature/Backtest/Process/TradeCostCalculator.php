<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Process;

use App\Feature\Backtest\Config\TradeCostComponentConfig;
use App\Platform\Native\NativeKernel;
use InvalidArgumentException;

final class TradeCostCalculator
{
    public function __construct(
        private readonly ?NativeKernel $native = null,
    ) {}

    public function transaction(
        TradeCostComponentConfig $component,
        float $quantity,
        float $transactionValue,
        bool $chargePerOrder,
    ): float {
        if (! in_array($component->method, ['per_order', 'transaction_value_percent', 'per_quantity'], true)) {
            throw new InvalidArgumentException("Unsupported transaction cost method: {$component->method}.");
        }

        return ($this->native ?? new NativeKernel)->tradeCosts(
            [$component],
            [$chargePerOrder],
            [true],
            $quantity,
            $transactionValue,
        )[0];
    }

    public function holding(
        TradeCostComponentConfig $component,
        float $entryNotionalDays,
    ): float {
        if ($component->method !== 'daily_notional_percent') {
            throw new InvalidArgumentException("Unsupported holding cost method: {$component->method}.");
        }

        return ($this->native ?? new NativeKernel)->tradeCosts(
            [$component],
            [true],
            [true],
            0.0,
            $entryNotionalDays,
        )[0];
    }
}
