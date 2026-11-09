<?php

declare(strict_types=1);

namespace Nikaido\Strategy\Models;

use Exact\Collection\Vec;

final readonly class StrategyMarketEvent
{
    public IntrabarPricePoint $current;

    /**
     * @param  Vec<object>  $previousCandles
     */
    public function __construct(
        public Vec $previousCandles,
        public IntrabarPricePoint $currentBar,
    ) {
        $this->current = $currentBar;
    }
}
