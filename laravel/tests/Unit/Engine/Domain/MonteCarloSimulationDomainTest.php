<?php

declare(strict_types=1);

namespace Tests\Unit\Engine\Domain;

use App\Feature\Evaluation\Config\MonteCarloSimulationConfig;
use App\Feature\Evaluation\Data\MonteCarloTrade;
use App\Feature\Evaluation\Process\MonteCarloSimulationProcess;
use App\Platform\Native\NativeEngine;
use Exact\Collection\Vec;
use Exact\Type\Option\Option;
use InvalidArgumentException;
use Tests\TestCase;

class MonteCarloSimulationDomainTest extends TestCase
{
    public function test_shuffle_keeps_historical_sample_size_and_pnl_sum(): void
    {
        $result = $this->simulate(
            [10.0, -105.0],
            new MonteCarloSimulationConfig(
                simulationCount: 20,
                method: MonteCarloSimulationConfig::METHOD_SHUFFLE,
                initialCapital: 100,
                randomSeed: 43,
            ),
        );

        $this->assertCount(20, $result['distributions']['final_equity']);
        $this->assertContains(0.0, $result['distributions']['final_equity']);
        $this->assertContains(5.0, $result['distributions']['final_equity']);
        $this->assertNotContains(120.0, $result['distributions']['final_equity']);
        $this->assertSame(2, $result['config']['trades_per_simulation']);
    }

    public function test_bootstrap_uses_configured_sample_size_and_allows_repeated_trades(): void
    {
        $result = $this->simulate(
            [10.0, -5.0],
            new MonteCarloSimulationConfig(
                simulationCount: 200,
                tradesPerSimulation: 3,
                method: MonteCarloSimulationConfig::METHOD_BOOTSTRAP,
                initialCapital: 100,
                randomSeed: 17,
            ),
        );

        $this->assertSame(3, $result['config']['trades_per_simulation']);
        $this->assertContains(130.0, $result['distributions']['final_equity']);
        $this->assertCount(200, $result['distributions']['maximum_drawdown_percent']);
    }

    public function test_random_seed_reproduces_identical_bootstrap_results(): void
    {
        $config = new MonteCarloSimulationConfig(
            simulationCount: 100,
            tradesPerSimulation: 4,
            method: MonteCarloSimulationConfig::METHOD_BOOTSTRAP,
            initialCapital: 500,
            randomSeed: 123456,
        );

        $first = $this->simulate([15.0, -20.0, 7.5], $config);
        $second = $this->simulate([15.0, -20.0, 7.5], $config);

        $this->assertSame($first, $second);
    }

    public function test_persisted_pair_results_use_native_distribution_summaries_and_histograms(): void
    {
        $native = $this->createMock(NativeEngine::class);
        $native->expects($this->once())
            ->method('evaluate')
            ->with('persisted_pair_monte_carlo', [
                'run_id' => 27,
                'pair_run_id' => 39,
                'simulation_count' => 2,
                'trades_per_simulation' => 0,
                'method' => 1,
                'risk_model' => 0,
                'initial_capital' => 100.0,
                'drawdown_threshold_percent' => 20.0,
                'random_seed' => 17,
            ])
            ->willReturn([
                'equities' => [100.0, 120.0],
                'drawdowns' => [0.0, 5.0],
                'drawdownAmounts' => [0.0, 5.0],
                'tradesPerSimulation' => 3,
                'metrics' => [
                    'finalEquity' => [
                        'median' => 110.0,
                        'mean' => 110.0,
                        'p5' => 101.0,
                        'p25' => 105.0,
                        'p75' => 115.0,
                        'p95' => 119.0,
                    ],
                    'maximumDrawdownPercent' => ['median' => 2.5, 'p95' => 4.75, 'worst' => 5.0],
                    'maximumDrawdownAmount' => ['median' => 2.5, 'p95' => 4.75, 'worst' => 5.0],
                    'probabilityOfLoss' => 50.0,
                    'probabilityOfDrawdown' => 0.0,
                ],
                'finalEquityHistogram' => $this->histogramCounts([1, 1]),
                'maximumDrawdownPercentHistogram' => $this->histogramCounts([1, 1]),
            ]);

        $result = (new MonteCarloSimulationProcess($native))->executePersistedPair(
            27,
            39,
            new MonteCarloSimulationConfig(
                simulationCount: 2,
                method: MonteCarloSimulationConfig::METHOD_BOOTSTRAP,
                initialCapital: 100.0,
                randomSeed: 17,
            ),
        );

        $this->assertSame(110.0, $result->metrics->finalEquity->median);
        $this->assertSame([100.0, 120.0], $result->finalEquities->toArray());
        $histogramCounts = $result->finalEquityHistogram->map(
            static fn ($bin): int => $bin->count,
        )->toArray();
        $this->assertSame([1, 1], array_slice($histogramCounts, 0, 2));
    }

    public function test_persisted_overall_results_send_run_metadata_to_native(): void
    {
        $native = $this->createMock(NativeEngine::class);
        $native->expects($this->once())
            ->method('evaluate')
            ->with('persisted_overall_monte_carlo', [
                'run_id' => 27,
                'pair_run_id' => 0,
                'simulation_count' => 2,
                'trades_per_simulation' => 0,
                'method' => 0,
                'risk_model' => 0,
                'initial_capital' => 100.0,
                'drawdown_threshold_percent' => 20.0,
                'random_seed' => 17,
                'configuration_json' => '{"capital_mode":"shared"}',
                'market_type_name' => 'Forex',
            ])
            ->willReturn([
                'equities' => [152.0, 152.0],
                'drawdowns' => [0.0, 0.0],
                'drawdownAmounts' => [0.0, 0.0],
                'tradesPerSimulation' => 2,
                'metrics' => [
                    'finalEquity' => [
                        'median' => 152.0,
                        'mean' => 152.0,
                        'p5' => 152.0,
                        'p25' => 152.0,
                        'p75' => 152.0,
                        'p95' => 152.0,
                    ],
                    'maximumDrawdownPercent' => ['median' => 0.0, 'p95' => 0.0, 'worst' => 0.0],
                    'maximumDrawdownAmount' => ['median' => 0.0, 'p95' => 0.0, 'worst' => 0.0],
                    'probabilityOfLoss' => 0.0,
                    'probabilityOfDrawdown' => 0.0,
                ],
                'finalEquityHistogram' => $this->histogramCounts([2]),
                'maximumDrawdownPercentHistogram' => $this->histogramCounts([2]),
            ]);

        $result = (new MonteCarloSimulationProcess($native))->executePersistedOverall(
            27,
            ['capital_mode' => 'shared'],
            'Forex',
            new MonteCarloSimulationConfig(
                simulationCount: 2,
                method: MonteCarloSimulationConfig::METHOD_SHUFFLE,
                initialCapital: 100.0,
                randomSeed: 17,
            ),
        );

        $this->assertSame(152.0, $result->metrics->finalEquity->median);
        $this->assertSame([152.0, 152.0], $result->finalEquities->toArray());
    }

    public function test_compounded_model_uses_pnl_over_capital_at_open_as_trade_return(): void
    {
        $result = $this->simulate(
            [20.0],
            new MonteCarloSimulationConfig(
                simulationCount: 1,
                initialCapital: 500,
                randomSeed: 1,
                riskModel: MonteCarloSimulationConfig::RISK_MODEL_COMPOUNDED_RETURN,
            ),
        );

        $this->assertSame([600.0], $result['distributions']['final_equity']);
    }

    public function test_drawdown_percentiles_and_probabilities_use_all_simulation_results(): void
    {
        $result = $this->simulate(
            [-25.0],
            new MonteCarloSimulationConfig(
                simulationCount: 20,
                method: MonteCarloSimulationConfig::METHOD_BOOTSTRAP,
                initialCapital: 100,
                randomSeed: 2,
                drawdownThreshold: 25,
            ),
        );

        $this->assertSame(75.0, $result['metrics']['final_equity']['median']);
        $this->assertSame(75.0, $result['metrics']['final_equity']['mean']);
        $this->assertSame(75.0, $result['metrics']['final_equity']['p5']);
        $this->assertSame(75.0, $result['metrics']['final_equity']['p25']);
        $this->assertSame(75.0, $result['metrics']['final_equity']['p75']);
        $this->assertSame(75.0, $result['metrics']['final_equity']['p95']);
        $this->assertSame(25.0, $result['metrics']['maximum_drawdown_percent']['median']);
        $this->assertSame(25.0, $result['metrics']['maximum_drawdown_percent']['p95']);
        $this->assertSame(25.0, $result['metrics']['maximum_drawdown_amount']['worst']);
        $this->assertEquals(100.0, $result['metrics']['probability_of_loss']);
        $this->assertEquals(100.0, $result['metrics']['probability_of_drawdown']);
        $this->assertSame(20, array_sum(array_column($result['histograms']['final_equity'], 'count')));
    }

    public function test_maximum_drawdown_tracks_a_peak_above_initial_equity(): void
    {
        $result = $this->simulate(
            [10.0, -15.0],
            new MonteCarloSimulationConfig(
                simulationCount: 100,
                method: MonteCarloSimulationConfig::METHOD_SHUFFLE,
                initialCapital: 100,
                randomSeed: 44,
            ),
        );

        $this->assertSame(15.0, $result['metrics']['maximum_drawdown_amount']['worst']);
        $this->assertSame(15.0, $result['metrics']['maximum_drawdown_percent']['worst']);
    }

    public function test_zero_and_winning_pl_values_do_not_cause_division_by_zero(): void
    {
        $zero = $this->simulate(
            [0.0],
            new MonteCarloSimulationConfig(simulationCount: 3, initialCapital: 100, randomSeed: 5),
        );
        $winners = $this->simulate(
            [5.0, 10.0],
            new MonteCarloSimulationConfig(simulationCount: 3, initialCapital: 100, randomSeed: 5),
        );

        $this->assertEquals(0.0, $zero['metrics']['probability_of_loss']);
        $this->assertSame(0.0, $zero['metrics']['maximum_drawdown_percent']['worst']);
        $this->assertEquals(0.0, $winners['metrics']['probability_of_loss']);
    }

    public function test_empty_closed_trade_sample_is_rejected(): void
    {
        $this->expectException(InvalidArgumentException::class);
        (new MonteCarloSimulationProcess)->execute(
            Vec::empty(),
            new MonteCarloSimulationConfig,
        );
    }

    public function test_shuffle_rejects_a_sample_size_different_from_historical_count(): void
    {
        $this->expectException(InvalidArgumentException::class);
        $this->simulate(
            [10.0, -5.0],
            new MonteCarloSimulationConfig(
                tradesPerSimulation: 1,
                method: MonteCarloSimulationConfig::METHOD_SHUFFLE,
            ),
        );
    }

    public function test_compounded_model_requires_a_valid_opening_equity(): void
    {
        $this->expectException(InvalidArgumentException::class);
        (new MonteCarloSimulationProcess)->execute(
            Vec::of(new MonteCarloTrade(10.0, Option::some(0.0))),
            new MonteCarloSimulationConfig(
                riskModel: MonteCarloSimulationConfig::RISK_MODEL_COMPOUNDED_RETURN,
            ),
        );
    }

    /**
     * @param  list<float>  $profitLosses
     * @return array<string, mixed>
     */
    private function simulate(array $profitLosses, MonteCarloSimulationConfig $config): array
    {
        $trades = Vec::fromArray($profitLosses)->map(
            static fn (float $profitLoss): MonteCarloTrade => new MonteCarloTrade(
                $profitLoss,
                Option::some(100.0),
            ),
        );

        return (new MonteCarloSimulationProcess)->execute($trades, $config)->toArray();
    }

    /**
     * @param  list<int>  $counts
     * @return list<array{from: float, to: float, count: int}>
     */
    private function histogramCounts(array $counts): array
    {
        return array_map(
            static fn (int $index): array => [
                'from' => (float) $index,
                'to' => (float) ($index + 1),
                'count' => $counts[$index] ?? 0,
            ],
            range(0, 9),
        );
    }
}
