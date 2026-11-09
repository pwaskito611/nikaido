<?php

declare(strict_types=1);

namespace App\Platform\Strategy;

use Nikaido\Strategy\Models\StrategyDecision;
use Nikaido\Strategy\Models\StrategyExecutionContext;
use Nikaido\Strategy\Models\StrategyMarketEvent;

class Strategy
{
    /**
     * @param  iterable<StrategyMarketEvent>  $marketEvents
     * @param  array<string, mixed>|null  $state
     * @return \Generator<int, StrategyDecision, mixed, array<string, mixed>>
     */
    public function execute(iterable $marketEvents, StrategyExecutionContext $context, ?array $state = null): iterable
    {
        return \Nikaido\Strategy\main($marketEvents, $context, $state);
    }
}
