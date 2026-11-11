<?php

declare(strict_types=1);

namespace App\Feature\Evaluation\Process;

use App\Feature\Evaluation\Config\MonteCarloSimulationConfig;
use App\Feature\Evaluation\Data\MonteCarloDrawdownMetrics;
use App\Feature\Evaluation\Data\MonteCarloEquityMetrics;
use App\Feature\Evaluation\Data\MonteCarloHistogramBin;
use App\Feature\Evaluation\Data\MonteCarloSimulationMetrics;
use App\Feature\Evaluation\Data\MonteCarloSimulationResult;
use App\Feature\Evaluation\Data\MonteCarloTrade;
use App\Platform\Native\NativeEngine;
use Exact\Collection\Vec;
use Exact\Query\Query;
use Gauss\Statistics\Statistics;
use InvalidArgumentException;

class MonteCarloSimulationProcess
{
    public function __construct(
        private readonly ?NativeEngine $native = null,
    ) {}

    /**
     * @param  Vec<MonteCarloTrade>  $historicalTrades
     */
    public function execute(Vec $historicalTrades, MonteCarloSimulationConfig $config): MonteCarloSimulationResult
    {
        if ($historicalTrades->isEmpty()) {
            throw new InvalidArgumentException('Monte Carlo simulation requires at least one closed trade with a numeric P/L.');
        }

        if ($config->riskModel === MonteCarloSimulationConfig::RISK_MODEL_COMPOUNDED_RETURN
            && $historicalTrades->exists(
                static fn (MonteCarloTrade $trade): bool => $trade->capitalAtOpen->exists(
                    static fn (float $capital): bool => $capital <= 0,
                ) || $trade->capitalAtOpen->isNone(),
            )) {
            throw new InvalidArgumentException('Compounded return requires a positive capital_at_open for every closed trade.');
        }

        if ($config->method === MonteCarloSimulationConfig::METHOD_SHUFFLE
            && $config->tradesPerSimulation !== null
            && $config->tradesPerSimulation !== $historicalTrades->count()) {
            throw new InvalidArgumentException('Shuffle simulations must use all historical trades exactly once.');
        }

        $tradesPerSimulation = $config->tradesPerSimulation ?? $historicalTrades->count();
        if ($config->simulationCount * $tradesPerSimulation > MonteCarloSimulationConfig::MAX_SIMULATED_TRADES) {
            throw new InvalidArgumentException('The requested simulation workload exceeds the supported limit.');
        }

        $trades = [];
        foreach ($historicalTrades as $trade) {
            $trades[] = [
                'profit_loss' => $trade->profitLoss,
                'capital_at_open' => $trade->capitalAtOpen->getOrElse(null),
            ];
        }
        $distribution = ($this->native ?? new NativeEngine)->evaluate('monte_carlo', [
            'trades' => $trades,
            'simulation_count' => $config->simulationCount,
            'trades_per_simulation' => $tradesPerSimulation,
            'method' => $config->method === MonteCarloSimulationConfig::METHOD_SHUFFLE ? 0 : 1,
            'risk_model' => $config->riskModel === MonteCarloSimulationConfig::RISK_MODEL_FIXED_MONETARY_PL ? 0 : 1,
            'initial_capital' => $config->initialCapital,
            'random_seed' => $config->randomSeed ?? random_int(0, 2147483647),
        ]);

        return $this->resultFromDistributions(
            $distribution['equities'],
            $distribution['drawdowns'],
            $distribution['drawdownAmounts'],
            $config,
            $tradesPerSimulation,
        );
    }

    public function executePersistedPair(
        int $runId,
        int $pairRunId,
        MonteCarloSimulationConfig $config,
    ): MonteCarloSimulationResult {
        $nativeResult = ($this->native ?? new NativeEngine)->evaluate(
            'persisted_pair_monte_carlo',
            $this->persistedMonteCarloInput($runId, $pairRunId, $config),
        );

        return new MonteCarloSimulationResult(
            config: $config,
            tradesPerSimulation: $nativeResult['tradesPerSimulation'],
            metrics: new MonteCarloSimulationMetrics(
                finalEquity: new MonteCarloEquityMetrics(...$nativeResult['metrics']['finalEquity']),
                maximumDrawdownPercent: new MonteCarloDrawdownMetrics(...$nativeResult['metrics']['maximumDrawdownPercent']),
                maximumDrawdownAmount: new MonteCarloDrawdownMetrics(...$nativeResult['metrics']['maximumDrawdownAmount']),
                probabilityOfLoss: $nativeResult['metrics']['probabilityOfLoss'],
                probabilityOfDrawdown: $nativeResult['metrics']['probabilityOfDrawdown'],
            ),
            finalEquities: Vec::fromArray(array_map(static fn (int|float $value): float => (float) $value, $nativeResult['equities'])),
            maximumDrawdownsPercent: Vec::fromArray(array_map(static fn (int|float $value): float => (float) $value, $nativeResult['drawdowns'])),
            maximumDrawdownsAmount: Vec::fromArray(array_map(static fn (int|float $value): float => (float) $value, $nativeResult['drawdownAmounts'])),
            finalEquityHistogram: $this->histogramBins($nativeResult['finalEquityHistogram']),
            maximumDrawdownPercentHistogram: $this->histogramBins($nativeResult['maximumDrawdownPercentHistogram']),
        );
    }

    public function executePersistedOverall(
        int $runId,
        array $configuration,
        string $marketTypeName,
        MonteCarloSimulationConfig $config,
    ): MonteCarloSimulationResult {
        $nativeResult = ($this->native ?? new NativeEngine)->evaluate(
            'persisted_overall_monte_carlo',
            $this->persistedMonteCarloInput($runId, 0, $config) + [
                'configuration_json' => json_encode(
                    $configuration,
                    JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION,
                ),
                'market_type_name' => $marketTypeName,
            ],
        );

        return new MonteCarloSimulationResult(
            config: $config,
            tradesPerSimulation: $nativeResult['tradesPerSimulation'],
            metrics: new MonteCarloSimulationMetrics(
                finalEquity: new MonteCarloEquityMetrics(...$nativeResult['metrics']['finalEquity']),
                maximumDrawdownPercent: new MonteCarloDrawdownMetrics(...$nativeResult['metrics']['maximumDrawdownPercent']),
                maximumDrawdownAmount: new MonteCarloDrawdownMetrics(...$nativeResult['metrics']['maximumDrawdownAmount']),
                probabilityOfLoss: $nativeResult['metrics']['probabilityOfLoss'],
                probabilityOfDrawdown: $nativeResult['metrics']['probabilityOfDrawdown'],
            ),
            finalEquities: Vec::fromArray(array_map(static fn (int|float $value): float => (float) $value, $nativeResult['equities'])),
            maximumDrawdownsPercent: Vec::fromArray(array_map(static fn (int|float $value): float => (float) $value, $nativeResult['drawdowns'])),
            maximumDrawdownsAmount: Vec::fromArray(array_map(static fn (int|float $value): float => (float) $value, $nativeResult['drawdownAmounts'])),
            finalEquityHistogram: $this->histogramBins($nativeResult['finalEquityHistogram']),
            maximumDrawdownPercentHistogram: $this->histogramBins($nativeResult['maximumDrawdownPercentHistogram']),
        );
    }

    /**
     * @param  list<array{from: float, to: float, count: int}>  $bins
     * @return Vec<MonteCarloHistogramBin>
     */
    private function histogramBins(array $bins): Vec
    {
        return Vec::fromArray($bins)->map(
            static fn (array $bin): MonteCarloHistogramBin => new MonteCarloHistogramBin(
                from: $bin['from'],
                to: $bin['to'],
                count: $bin['count'],
            ),
        );
    }

    /**
     * @return array<string, int|float>
     */
    private function persistedMonteCarloInput(
        int $runId,
        int $pairRunId,
        MonteCarloSimulationConfig $config,
    ): array {
        return [
            'run_id' => $runId,
            'pair_run_id' => $pairRunId,
            'simulation_count' => $config->simulationCount,
            'trades_per_simulation' => $config->tradesPerSimulation ?? 0,
            'method' => $config->method === MonteCarloSimulationConfig::METHOD_SHUFFLE ? 0 : 1,
            'risk_model' => $config->riskModel === MonteCarloSimulationConfig::RISK_MODEL_FIXED_MONETARY_PL ? 0 : 1,
            'initial_capital' => $config->initialCapital,
            'drawdown_threshold_percent' => $config->drawdownThreshold,
            'random_seed' => $config->randomSeed ?? random_int(0, 2147483647),
        ];
    }

    /**
     * @param  list<float>  $equities
     * @param  list<float>  $drawdowns
     * @param  list<float>  $drawdownAmounts
     */
    private function resultFromDistributions(
        array $equities,
        array $drawdowns,
        array $drawdownAmounts,
        MonteCarloSimulationConfig $config,
        int $tradesPerSimulation,
    ): MonteCarloSimulationResult {
        $equities = array_map(static fn (int|float $value): float => (float) $value, $equities);
        $drawdowns = array_map(static fn (int|float $value): float => (float) $value, $drawdowns);
        $drawdownAmounts = array_map(static fn (int|float $value): float => (float) $value, $drawdownAmounts);
        $finalEquities = Vec::fromArray($equities);
        $drawdownsPercent = Vec::fromArray($drawdowns);
        $drawdownsAmount = Vec::fromArray($drawdownAmounts);

        $sortedFinalEquities = $this->sortedValues($finalEquities);
        $sortedDrawdownsPercent = $this->sortedValues($drawdownsPercent);
        $sortedDrawdownsAmount = $this->sortedValues($drawdownsAmount);
        $lossCount = $finalEquities->filter(
            static fn (float $equity): bool => $equity < $config->initialCapital,
        )->count();
        $drawdownCount = $drawdownsPercent->filter(
            static fn (float $drawdown): bool => $drawdown >= $config->drawdownThreshold,
        )->count();

        return new MonteCarloSimulationResult(
            config: $config,
            tradesPerSimulation: $tradesPerSimulation,
            metrics: new MonteCarloSimulationMetrics(
                finalEquity: new MonteCarloEquityMetrics(
                    median: $this->quantile($sortedFinalEquities, 0.5),
                    mean: (float) Statistics::mean($sortedFinalEquities->toArray(), precision: false)->value(),
                    p5: $this->quantile($sortedFinalEquities, 0.05),
                    p25: $this->quantile($sortedFinalEquities, 0.25),
                    p75: $this->quantile($sortedFinalEquities, 0.75),
                    p95: $this->quantile($sortedFinalEquities, 0.95),
                ),
                maximumDrawdownPercent: new MonteCarloDrawdownMetrics(
                    median: $this->quantile($sortedDrawdownsPercent, 0.5),
                    p95: $this->quantile($sortedDrawdownsPercent, 0.95),
                    worst: $sortedDrawdownsPercent->last(),
                ),
                maximumDrawdownAmount: new MonteCarloDrawdownMetrics(
                    median: $this->quantile($sortedDrawdownsAmount, 0.5),
                    p95: $this->quantile($sortedDrawdownsAmount, 0.95),
                    worst: $sortedDrawdownsAmount->last(),
                ),
                probabilityOfLoss: $lossCount / $config->simulationCount * 100,
                probabilityOfDrawdown: $drawdownCount / $config->simulationCount * 100,
            ),
            finalEquities: $sortedFinalEquities,
            maximumDrawdownsPercent: $sortedDrawdownsPercent,
            maximumDrawdownsAmount: $sortedDrawdownsAmount,
            finalEquityHistogram: $this->histogram($sortedFinalEquities),
            maximumDrawdownPercentHistogram: $this->histogram($sortedDrawdownsPercent),
        );
    }

    /**
     * @param  Vec<float>  $values
     * @return Vec<float>
     */
    private function sortedValues(Vec $values): Vec
    {
        return Query::from($values)
            ->sortBy(static fn (float $value): float => $value)
            ->execute();
    }

    /**
     * @param  Vec<float>  $values
     */
    private function quantile(Vec $values, float $quantile): float
    {
        return (float) Statistics::quantile($values->toArray(), $quantile, precision: false)->value();
    }

    /**
     * @param  Vec<float>  $values
     * @return Vec<MonteCarloHistogramBin>
     */
    private function histogram(Vec $values): Vec
    {
        $minimum = $values->first();
        $maximum = $values->last();
        $range = $maximum - $minimum;
        $binCounts = Query::from($values)->countBy(
            static fn (float $value): int => $maximum === $minimum
                ? 0
                : min((int) floor(($value - $minimum) / $range * 10), 9),
        );

        return Query::from(Vec::fromArray(range(0, 9)))
            ->select(static fn (int $index): MonteCarloHistogramBin => new MonteCarloHistogramBin(
                $minimum + $range * $index / 10,
                $minimum + $range * ($index + 1) / 10,
                $binCounts->getOrElse($index, 0),
            ))
            ->execute();
    }
}
