<?php

declare(strict_types=1);

namespace App\Feature\Evaluation\Data;

use Exact\Collection\Vec;
use InvalidArgumentException;

final readonly class SpreadStressTestResult
{
    /** @param Vec<SpreadStressTestTradeResult> $trades */
    public function __construct(
        public float $additionPips,
        public bool $synthetic,
        public int $tradesWithObservedSpread,
        public float $additionalEntryCost,
        public float $additionalExitCost,
        public float $baselineNetProfitLoss,
        public float $scenarioNetProfitLoss,
        public int $stopLossTouchedCount,
        public int $stopLossTriggeredBySpreadCount,
        public Vec $trades,
    ) {
        foreach ($trades as $trade) {
            if (! $trade instanceof SpreadStressTestTradeResult) {
                throw new InvalidArgumentException('Spread stress results must contain typed trade results.');
            }
        }
    }

    /** @return array<string, mixed> */
    public function toArray(): array
    {
        return [
            'addition_pips' => $this->additionPips,
            'synthetic' => $this->synthetic,
            'trades_with_observed_spread' => $this->tradesWithObservedSpread,
            'additional_entry_cost' => $this->additionalEntryCost,
            'additional_exit_cost' => $this->additionalExitCost,
            'additional_total_cost' => $this->additionalEntryCost + $this->additionalExitCost,
            'baseline_net_profit_loss' => $this->baselineNetProfitLoss,
            'scenario_net_profit_loss' => $this->scenarioNetProfitLoss,
            'net_profit_loss_change' => $this->scenarioNetProfitLoss - $this->baselineNetProfitLoss,
            'stop_loss_touched_count' => $this->stopLossTouchedCount,
            'stop_loss_triggered_by_spread_count' => $this->stopLossTriggeredBySpreadCount,
            'trades' => $this->trades->map(
                static fn (SpreadStressTestTradeResult $trade): array => $trade->toArray(),
            )->toArray(),
        ];
    }
}
