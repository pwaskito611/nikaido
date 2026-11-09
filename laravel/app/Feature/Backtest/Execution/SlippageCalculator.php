<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Execution;

use App\Feature\Backtest\Config\FixedSlippageConfig;
use App\Feature\Backtest\Config\SlippageDirection;
use App\Feature\Backtest\Config\SlippageDistribution;
use App\Feature\Backtest\Config\SlippageMode;
use App\Feature\MarketPrice\Model\MarketPrice;
use App\Platform\Native\NativeKernel;
use Random\Engine\Mt19937;
use Random\Randomizer;
use UnexpectedValueException;

final class SlippageCalculator
{
    private const RANDOM_RESOLUTION = 9007199254740991;

    private readonly Randomizer $randomizer;

    public function __construct(
        private readonly FixedSlippageConfig $config,
        private readonly ?NativeKernel $native = null,
    ) {
        $this->randomizer = new Randomizer(new Mt19937(
            $config->randomSeed ?? random_int(0, mt_getrandmax()),
        ));
    }

    public function apply(
        float $referencePrice,
        float $filledQuantity,
        float $pipSize,
        bool $isBuy,
        bool $isEntry,
        MarketPrice $candle,
    ): float {
        if (! is_finite($referencePrice) || $referencePrice <= 0
            || ! is_finite($filledQuantity) || $filledQuantity <= 0
            || ! is_finite($pipSize) || $pipSize <= 0) {
            throw new UnexpectedValueException('Slippage requires a positive finite reference price, fill quantity, and price increment.');
        }

        $slippagePips = match ($this->config->mode) {
            SlippageMode::Fixed => $this->config->fixedSlippage,
            SlippageMode::Dynamic => $this->dynamicSlippage($filledQuantity, $pipSize, $isEntry, $candle),
            SlippageMode::Random => $this->randomSlippage(),
        };
        $isAdverse = $this->config->direction === SlippageDirection::AdverseOnly
            || $this->randomizer->getInt(0, 1) === 1;

        return ($this->native ?? new NativeKernel)->backtestApplySlippage(
            $referencePrice,
            $slippagePips,
            $pipSize,
            $isAdverse ? $isBuy : ! $isBuy,
        );
    }

    private function dynamicSlippage(
        float $filledQuantity,
        float $pipSize,
        bool $isEntry,
        MarketPrice $candle,
    ): float {
        return ($this->native ?? new NativeKernel)->backtestDynamicSlippagePips(
            $filledQuantity,
            $pipSize,
            $this->config->baseSlippage,
            $this->config->volatilityFactor,
            $this->config->volumeImpactFactor,
            $this->config->spreadFactor,
            $this->config->maximumSlippage,
            $isEntry,
            $candle,
        );
    }

    private function randomSlippage(): float
    {
        if ($this->config->distribution === SlippageDistribution::Uniform) {
            return $this->config->minimumSlippage
                + $this->uniformUnit() * ($this->config->maximumSlippage - $this->config->minimumSlippage);
        }

        if ($this->config->standardDeviation === 0) {
            return $this->config->mean;
        }

        $first = max($this->uniformUnit(), 1 / self::RANDOM_RESOLUTION);
        $second = $this->uniformUnit();
        $standardNormal = sqrt(-2 * log($first)) * cos(2 * M_PI * $second);
        $sample = $this->config->mean + $this->config->standardDeviation * $standardNormal;

        if (! is_finite($sample)) {
            throw new UnexpectedValueException('Random slippage calculation produced a non-finite value.');
        }

        return min($this->config->maximumSlippage, max($this->config->minimumSlippage, $sample));
    }

    private function uniformUnit(): float
    {
        return $this->randomizer->getInt(0, self::RANDOM_RESOLUTION) / self::RANDOM_RESOLUTION;
    }
}
