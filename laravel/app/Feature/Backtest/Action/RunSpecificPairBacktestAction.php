<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Action;

use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\Backtest\Data\SpecificPairBacktestResult;
use App\Feature\Backtest\Process\SpecificPairBacktestProcess;
use App\Feature\CashFlows\Action\LoadMarketPairCashFlowsForBacktestAction;
use App\Feature\MarketPairs\Data\InvalidCfdContractSpecification;
use App\Feature\MarketPairs\Repository\MarketPairRepository;
use Illuminate\Validation\ValidationException;
use Nikaido\Strategy\Models\CashFlowDataCollection;

class RunSpecificPairBacktestAction
{
    public function __construct(
        private readonly MarketPairRepository $marketPairs,
        private readonly SpecificPairBacktestProcess $backtest,
        private readonly LoadMarketPairCashFlowsForBacktestAction $loadCashFlows,
    ) {}

    public function execute(SpecificPairTestConfig $config): SpecificPairBacktestResult
    {
        try {
            $marketData = $this->marketPairs->findWithPricesBetween(
                $config->base,
                $config->quote,
                $config->from,
                $config->to,
                $config->timeframeTypeId,
                $config->marketPairId,
            );
        } catch (InvalidCfdContractSpecification) {
            throw ValidationException::withMessages([
                'market_pair_id' => 'The selected pair has an incomplete or invalid CFD contract profile. Edit the pair in Market Pairs and complete all CFD contract fields before running this backtest.',
            ]);
        }

        if ($marketData->hasCandlesInRange === false
            || ($marketData->hasCandlesInRange === null && $marketData->candles->isEmpty())) {
            throw ValidationException::withMessages([
                'from' => 'No market price candles were found for this pair, timeframe, and date range.',
            ]);
        }

        $cashFlows = $config->includeCashFlows
            ? $this->loadCashFlows->execute((int) $marketData->marketPairId, $config->from, $config->to)
            : new CashFlowDataCollection;

        $result = $this->backtest->execute($config, $marketData, $cashFlows);
        if ($result->decisions->isEmpty()) {
            throw ValidationException::withMessages([
                'from' => 'No candles fall within the selected active hours and days.',
            ]);
        }

        return $result;
    }
}
