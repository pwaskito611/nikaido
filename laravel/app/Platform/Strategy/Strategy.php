<?php

declare(strict_types=1);

namespace App\Platform\Strategy;

use App\Platform\Native\NativeKernel;
use Nikaido\Strategy\Models\StrategyDecision;
use Nikaido\Strategy\Models\StrategyExecutionContext;
use Nikaido\Strategy\Models\StrategyMarketEvent;
use UnexpectedValueException;

class Strategy
{
    public function __construct(
        private readonly ?NativeKernel $native = null,
    ) {}

    /**
     * @param  iterable<StrategyMarketEvent>  $marketEvents
     * @param  array<string, mixed>|null  $state
     * @return \Generator<int, StrategyDecision, mixed, array<string, mixed>>
     */
    public function execute(iterable $marketEvents, StrategyExecutionContext $context, ?array $state = null): iterable
    {
        $native = $this->native ?? new NativeKernel;
        $nativeState = $native->newStrategyState();
        $historyInitialized = $state === null
            ? false
            : $native->loadStrategyState($nativeState, $state);
        foreach ($marketEvents as $event) {
            if (! $event instanceof StrategyMarketEvent) {
                throw new UnexpectedValueException('Strategy input must contain StrategyMarketEvent values.');
            }

            $step = $native->strategyStep($nativeState, $event, $context, ! $historyInitialized);
            $historyInitialized = $step['initialized'];
            yield $step['decision'];
        }

        return $native->strategyState($nativeState);
    }
}
