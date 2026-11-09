<?php

declare(strict_types=1);

namespace App\Feature\Evaluation\Data;

final readonly class SpreadStressTestTradeResult
{
    public function __construct(
        public int $orderId,
        public ?string $pair,
        public ?float $entrySpreadPips,
        public ?float $minimumSpreadPips,
        public ?float $maximumSpreadPips,
        public ?float $scenarioMinimumSpreadPips,
        public ?float $scenarioMaximumSpreadPips,
        public float $additionalEntryCost,
        public float $additionalExitCost,
        public bool $stopLossTouched,
        public bool $stopLossTriggeredBySpread,
        public ?float $baselineProfitLoss,
        public ?float $scenarioProfitLoss,
        public bool $synthetic,
    ) {}

    /** @return array<string, int|float|string|bool|null> */
    public function toArray(): array
    {
        return [
            'order_id' => $this->orderId,
            'pair' => $this->pair,
            'entry_spread_pips' => $this->entrySpreadPips,
            'minimum_spread_pips' => $this->minimumSpreadPips,
            'maximum_spread_pips' => $this->maximumSpreadPips,
            'scenario_minimum_spread_pips' => $this->scenarioMinimumSpreadPips,
            'scenario_maximum_spread_pips' => $this->scenarioMaximumSpreadPips,
            'additional_entry_cost' => $this->additionalEntryCost,
            'additional_exit_cost' => $this->additionalExitCost,
            'stop_loss_touched' => $this->stopLossTouched,
            'stop_loss_triggered_by_spread' => $this->stopLossTriggeredBySpread,
            'baseline_profit_loss' => $this->baselineProfitLoss,
            'scenario_profit_loss' => $this->scenarioProfitLoss,
            'synthetic' => $this->synthetic,
        ];
    }
}
