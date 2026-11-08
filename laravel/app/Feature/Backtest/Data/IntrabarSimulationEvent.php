<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Data;

use App\Feature\MarketPrice\Model\MarketPrice;
use Nikaido\Strategy\Models\StrategyMarketEvent;

final readonly class IntrabarSimulationEvent
{
    public function __construct(
        public MarketPrice $sourceCandle,
        public MarketPrice $executionCandle,
        public StrategyMarketEvent $strategyEvent,
    ) {}
}
