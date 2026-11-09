<?php

declare(strict_types=1);

namespace Nikaido\Strategy\Models;

final readonly class StrategyExecutionResult
{
    /**
     * @param  array<string, mixed>  $state
     */
    public function __construct(
        public StrategyDecision $decision,
        public array $state,
    ) {}
}
