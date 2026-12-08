<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Action;

use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\MarketPairs\Data\InvalidCfdContractSpecification;
use App\Feature\MarketPairs\Data\NoMarketPriceData;
use App\Platform\Native\NativeEngine;
use Illuminate\Validation\ValidationException;
use UnexpectedValueException;

class RunSpecificPairBacktestAction
{
    public function __construct(
        private readonly NativeEngine $engine,
    ) {}

    /**
     * @return array{schema_version: int, execution_key: string, status: string, result: array<string, mixed>}
     */
    public function execute(SpecificPairTestConfig $config): array
    {
        if ($config->marketPairId === null || $config->timeframeTypeId === null) {
            throw ValidationException::withMessages([
                'market_pair_id' => 'A market pair and timeframe are required to run this backtest.',
            ]);
        }

        try {
            $response = $this->engine->backtest($config);
        } catch (InvalidCfdContractSpecification) {
            throw ValidationException::withMessages([
                'market_pair_id' => 'The selected pair has an incomplete or invalid CFD contract profile. Edit the pair in Market Pairs and complete all CFD contract fields before running this backtest.',
            ]);
        } catch (NoMarketPriceData $exception) {
            throw ValidationException::withMessages([
                'from' => $exception->getMessage(),
            ]);
        }
        if (! is_array($response['result']['results'] ?? null)) {
            throw new UnexpectedValueException('The native engine returned a result without its decision list.');
        }
        if (! is_numeric($response['result']['evaluated_candle_count'] ?? null)
            || (int) $response['result']['evaluated_candle_count'] < 1) {
            throw ValidationException::withMessages([
                'from' => 'No candles were found within the selected date range, active hours, and days.',
            ]);
        }

        return $response;
    }

    public function persist(SpecificPairTestConfig $config, int $marketPairId, int $pairRunId): void
    {
        if ($config->marketPairId !== $marketPairId || $config->timeframeTypeId === null) {
            throw ValidationException::withMessages([
                'market_pair_id' => 'A market pair and timeframe are required to run this backtest.',
            ]);
        }

        try {
            $this->engine->backtest($config, $pairRunId);
        } catch (InvalidCfdContractSpecification) {
            throw ValidationException::withMessages([
                'market_pair_id' => 'The selected pair has an incomplete or invalid CFD contract profile. Edit the pair in Market Pairs and complete all CFD contract fields before running this backtest.',
            ]);
        } catch (NoMarketPriceData $exception) {
            throw ValidationException::withMessages([
                'from' => $exception->getMessage(),
            ]);
        }
    }
}
