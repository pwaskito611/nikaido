<?php

declare(strict_types=1);

namespace App\Feature\Evaluation\Data\Analysis;

use DateTimeInterface;
use UnexpectedValueException;

final readonly class BacktestAnalysisDecision
{
    private function __construct(
        public BacktestAnalysisTimestamp $timestamp,
        public ?string $pair,
        public ?string $phase,
        public ?float $bid,
        public ?float $ask,
        private BacktestPresentationData $presentationData,
    ) {}

    /**
     * @param  array<string, mixed>  $decision
     */
    public static function fromArray(array $decision, ?string $defaultPair = null): self
    {
        $candle = $decision['candle'] ?? null;
        $candleData = is_array($candle) ? $candle : (is_object($candle) ? get_object_vars($candle) : []);
        $timestamp = is_array($candle)
            ? ($candle['price_date'] ?? null)
            : (is_object($candle) ? ($candle->price_date ?? null) : null);

        if ($timestamp instanceof DateTimeInterface) {
            $timestamp = $timestamp->format('Y-m-d H:i:s');
        }
        $pair = $decision['pair'] ?? $defaultPair;
        if ($pair !== null && ! is_string($pair)) {
            throw new UnexpectedValueException('Backtest decision pair must be a string when present.');
        }
        $phase = $candleData['intrabar_phase'] ?? null;
        if ($phase !== null && ! is_string($phase)) {
            throw new UnexpectedValueException('Backtest decision phase must be a string when present.');
        }

        return new self(
            BacktestAnalysisTimestamp::fromPersistedValue($timestamp, 'decision candle timestamp'),
            $pair,
            $phase,
            self::quote($candleData['bid_open'] ?? null, 'bid quote'),
            self::quote($candleData['ask_open'] ?? null, 'ask quote'),
            BacktestPresentationData::fromExternal($decision),
        );
    }

    /** @return array<string, mixed> */
    public function toPresentationArray(): array
    {
        return $this->presentationData->toExternal();
    }

    private static function quote(mixed $value, string $field): ?float
    {
        if ($value === null) {
            return null;
        }
        if (! is_numeric($value) || ! is_finite((float) $value)) {
            throw new UnexpectedValueException("Backtest decision {$field} must be finite when present.");
        }

        return (float) $value;
    }
}
