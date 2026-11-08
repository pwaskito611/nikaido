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
     * @return iterable<int, StrategyDecision>
     */
    public function execute(iterable $marketEvents, StrategyExecutionContext $context): iterable
    {
        return \Nikaido\Strategy\main($marketEvents, $context);
    }
}
