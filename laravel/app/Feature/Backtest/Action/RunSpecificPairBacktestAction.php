<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Action;

use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\Backtest\Data\SpecificPairBacktestResult;
use App\Feature\Backtest\Process\SpecificPairBacktestProcess;
use App\Feature\MarketPairs\Data\InvalidCfdContractSpecification;
use App\Feature\MarketPairs\Data\NoMarketPriceData;
use Illuminate\Validation\ValidationException;

class RunSpecificPairBacktestAction
{
    public function __construct(
        private readonly SpecificPairBacktestProcess $backtest,
    ) {}

    public function execute(SpecificPairTestConfig $config): SpecificPairBacktestResult
    {
        if ($config->marketPairId === null || $config->timeframeTypeId === null) {
            throw ValidationException::withMessages([
                'market_pair_id' => 'A market pair and timeframe are required to run this backtest.',
            ]);
        }

        try {
            $result = $this->backtest->executeDatabaseBacktest($config, $config->marketPairId);
        } catch (InvalidCfdContractSpecification) {
            throw ValidationException::withMessages([
                'market_pair_id' => 'The selected pair has an incomplete or invalid CFD contract profile. Edit the pair in Market Pairs and complete all CFD contract fields before running this backtest.',
            ]);
        } catch (NoMarketPriceData $exception) {
            throw ValidationException::withMessages([
                'from' => $exception->getMessage(),
            ]);
        }
        if ($result->decisions->isEmpty()) {
            throw ValidationException::withMessages([
                'from' => 'No candles were found within the selected date range, active hours, and days.',
            ]);
        }

        return $result;
    }
}
