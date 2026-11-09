<?php

declare(strict_types=1);

namespace App\Platform\Strategy;

use Nikaido\Strategy\Models\StrategyDecision;
use Nikaido\Strategy\Models\StrategyExecutionContext;
use Nikaido\Strategy\Models\StrategyMarketEvent;
use UnexpectedValueException;

class Strategy
{
    /**
     * @param  iterable<StrategyMarketEvent>  $marketEvents
     * @param  array<string, mixed>|null  $state
     * @return \Generator<int, StrategyDecision, mixed, array<string, mixed>>
     */
    public function execute(iterable $marketEvents, StrategyExecutionContext $context, ?array $state = null): iterable
    {
        $state ??= [];
        foreach ($marketEvents as $event) {
            if (! $event instanceof StrategyMarketEvent) {
                throw new UnexpectedValueException('Strategy input must contain StrategyMarketEvent values.');
            }

            $result = \Nikaido\Strategy\main($event, $context, $state);
            $state = $result->state;

            yield $result->decision;
        }

        return $state;
    }
}
