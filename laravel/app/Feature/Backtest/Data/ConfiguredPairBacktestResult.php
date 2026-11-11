<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Data;

use DateTimeInterface;

final readonly class ConfiguredPairBacktestResult
{
    /**
     * @param  array<string, mixed>  $backtest
     */
    public function __construct(
        public string $pair,
        public string $timeframe,
        public DateTimeInterface $from,
        public DateTimeInterface $to,
        public array $backtest,
    ) {}

    /** @return array<string, mixed> */
    public function toPersistedArray(): array
    {
        return array_replace($this->backtest, [
            'pair' => $this->pair,
            'timeframe' => $this->timeframe,
            'from' => $this->from->format('Y-m-d H:i:s'),
            'to' => $this->to->format('Y-m-d H:i:s'),
        ]);
    }
}
