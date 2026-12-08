<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Action;

use App\Feature\Backtest\Config\ConfiguredPairBacktestInput;
use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\Backtest\Data\ConfiguredPairBacktestResult;
use App\Feature\MarketPairs\Model\MarketPair;
use App\Feature\MarketPairs\Repository\MarketPairRepository;
use App\Feature\Timeframes\Model\TimeframeType;
use App\Feature\Timeframes\Repository\TimeframeTypeRepository;

class RunConfiguredPairBacktestAction
{
    public function __construct(
        private readonly MarketPairRepository $marketPairs,
        private readonly TimeframeTypeRepository $timeframes,
        private readonly RunSpecificPairBacktestAction $runBacktest,
    ) {}

    public function execute(ConfiguredPairBacktestInput $input): ConfiguredPairBacktestResult
    {
        [$pair, $timeframe, $config] = $this->resolveConfiguration($input);
        $response = $this->runBacktest->execute($config);

        return new ConfiguredPairBacktestResult(
            pair: $pair->base.'/'.$pair->quote,
            timeframe: $timeframe->name,
            from: $input->from,
            to: $input->to,
            backtest: $response['result'],
        );
    }

    public function persist(ConfiguredPairBacktestInput $input, int $pairRunId): void
    {
        [$pair, , $config] = $this->resolveConfiguration($input);
        $this->runBacktest->persist($config, $pair->id, $pairRunId);
    }

    /** @return array{0: MarketPair, 1: TimeframeType, 2: SpecificPairTestConfig} */
    private function resolveConfiguration(ConfiguredPairBacktestInput $input): array
    {
        $pair = $this->marketPairs->findOrFail($input->marketPairId);
        $timeframe = $this->timeframes->findOrFail($input->timeframeTypeId);
        $config = new SpecificPairTestConfig(
            base: $pair->base,
            quote: $pair->quote,
            from: $input->from,
            to: $input->to,
            activeFrom: $input->activeSchedule,
            marketPairId: $pair->id,
            timeframeTypeId: $input->timeframeTypeId,
            initialCapital: $input->initialCapital,
            excludedDays: $input->excludedDays,
            slippage: $input->slippage,
            partialFill: $input->partialFill,
            tradeCosts: $input->tradeCosts,
            includeCashFlows: $input->includeCashFlows,
            cpuProcessCount: $input->cpuProcessCount,
            useFundamentals: $input->useFundamentals,
            useRelatedPairs: $input->useRelatedPairs,
        );

        return [$pair, $timeframe, $config];
    }
}
