<?php

declare(strict_types=1);

namespace Tests\Feature;

use App\Feature\Backtest\Action\RunSpecificPairBacktestAction;
use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\Backtest\Data\BacktestDecision;
use App\Feature\Backtest\Data\BacktestExecutionConfiguration;
use App\Feature\Backtest\Data\SpecificPairBacktestResult;
use App\Feature\Backtest\Process\SpecificPairBacktestProcess;
use App\Feature\MarketPairs\Data\InvalidCfdContractSpecification;
use App\Feature\MarketPairs\Data\NoMarketPriceData;
use App\Feature\MarketPrice\Model\MarketPrice;
use DateTimeImmutable;
use Exact\Collection\Vec;
use Exact\Type\Option\Option;
use Illuminate\Validation\ValidationException;
use Mockery;
use Nikaido\Strategy\Enums\StrategySignal;
use Tests\TestCase;

class RunSpecificPairBacktestActionFeatureTest extends TestCase
{
    public function test_it_delegates_the_pair_and_timeframe_ids_to_the_native_process(): void
    {
        $config = $this->config(marketPairId: 42, timeframeTypeId: 7);
        $result = $this->fakeResult($config, true);
        $process = Mockery::mock(SpecificPairBacktestProcess::class);
        $process->shouldReceive('executeDatabaseBacktest')
            ->once()
            ->with($config, 42)
            ->andReturn($result);
        $this->app->instance(SpecificPairBacktestProcess::class, $process);

        $this->assertSame($result, app(RunSpecificPairBacktestAction::class)->execute($config));
    }

    public function test_it_rejects_configuration_without_native_database_identifiers(): void
    {
        $process = Mockery::mock(SpecificPairBacktestProcess::class);
        $process->shouldNotReceive('executeDatabaseBacktest');
        $this->app->instance(SpecificPairBacktestProcess::class, $process);

        try {
            app(RunSpecificPairBacktestAction::class)->execute($this->config());
            $this->fail('A database-backed backtest requires pair and timeframe IDs.');
        } catch (ValidationException $exception) {
            $this->assertSame(
                'A market pair and timeframe are required to run this backtest.',
                $exception->errors()['market_pair_id'][0],
            );
        }
    }

    public function test_it_rejects_a_native_result_without_active_decisions(): void
    {
        $config = $this->config(marketPairId: 42, timeframeTypeId: 7);
        $process = Mockery::mock(SpecificPairBacktestProcess::class);
        $process->shouldReceive('executeDatabaseBacktest')
            ->once()
            ->with($config, 42)
            ->andReturn($this->fakeResult($config, false));
        $this->app->instance(SpecificPairBacktestProcess::class, $process);

        try {
            app(RunSpecificPairBacktestAction::class)->execute($config);
            $this->fail('A backtest without active decisions must be rejected.');
        } catch (ValidationException $exception) {
            $this->assertSame(
                'No candles were found within the selected date range, active hours, and days.',
                $exception->errors()['from'][0],
            );
        }
    }

    public function test_it_translates_native_pair_validation_errors(): void
    {
        $config = $this->config(marketPairId: 42, timeframeTypeId: 7);
        $process = Mockery::mock(SpecificPairBacktestProcess::class);
        $process->shouldReceive('executeDatabaseBacktest')
            ->once()
            ->with($config, 42)
            ->andThrow(new InvalidCfdContractSpecification('invalid contract'));
        $this->app->instance(SpecificPairBacktestProcess::class, $process);

        try {
            app(RunSpecificPairBacktestAction::class)->execute($config);
            $this->fail('Invalid native contract data must become a pair validation error.');
        } catch (ValidationException $exception) {
            $this->assertArrayHasKey('market_pair_id', $exception->errors());
        }
    }

    public function test_it_translates_native_missing_market_data_errors(): void
    {
        $config = $this->config(marketPairId: 42, timeframeTypeId: 7);
        $process = Mockery::mock(SpecificPairBacktestProcess::class);
        $process->shouldReceive('executeDatabaseBacktest')
            ->once()
            ->with($config, 42)
            ->andThrow(new NoMarketPriceData('No market price data.'));
        $this->app->instance(SpecificPairBacktestProcess::class, $process);

        try {
            app(RunSpecificPairBacktestAction::class)->execute($config);
            $this->fail('Missing native market data must become a date validation error.');
        } catch (ValidationException $exception) {
            $this->assertSame('No market price data.', $exception->errors()['from'][0]);
        }
    }

    private function config(?int $marketPairId = null, ?int $timeframeTypeId = null): SpecificPairTestConfig
    {
        return new SpecificPairTestConfig(
            base: 'EUR',
            quote: 'USD',
            from: new DateTimeImmutable('2026-10-09 00:00:00'),
            to: new DateTimeImmutable('2026-10-09 23:59:59'),
            activeFrom: false,
            activeUntil: false,
            marketPairId: $marketPairId,
            timeframeTypeId: $timeframeTypeId,
        );
    }

    private function fakeResult(SpecificPairTestConfig $config, bool $hasDecision): SpecificPairBacktestResult
    {
        $decisions = [];
        if ($hasDecision) {
            $candle = new MarketPrice;
            $candle->setRawAttributes(['id' => 1, 'price_date' => '2026-10-09 09:00:00'], true);
            $decisions[] = new BacktestDecision(
                candle: $candle,
                entered: false,
                signal: StrategySignal::None,
                quantity: Option::none(),
                quantityUnit: 'units',
                stopLoss: Option::none(),
                takeProfit: Option::none(),
            );
        }

        return new SpecificPairBacktestResult(
            decisions: Vec::fromArray($decisions),
            orders: Vec::fromArray([]),
            initialCapital: $config->initialCapital,
            quantityUnit: 'units',
            unitsPerLot: 1.0,
            quantityMultiplier: 1.0,
            endingCapital: $config->initialCapital,
            executionConfiguration: new BacktestExecutionConfiguration(
                $config->slippage,
                $config->partialFill,
                $config->tradeCosts,
                $config->includeCashFlows,
            ),
            cashFlows: Vec::fromArray([]),
        );
    }
}
