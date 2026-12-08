<?php

declare(strict_types=1);

namespace Tests\Feature;

use App\Feature\Backtest\Action\RunSpecificPairBacktestAction;
use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\MarketPairs\Data\InvalidCfdContractSpecification;
use App\Feature\MarketPairs\Data\NoMarketPriceData;
use App\Platform\Native\NativeEngine;
use DateTimeImmutable;
use Illuminate\Validation\ValidationException;
use Mockery;
use Tests\TestCase;

class RunSpecificPairBacktestActionFeatureTest extends TestCase
{
    public function test_it_delegates_the_pair_and_timeframe_ids_to_the_native_engine(): void
    {
        $config = $this->config(marketPairId: 42, timeframeTypeId: 7);
        $response = $this->response([['signal' => 'long']]);
        $engine = Mockery::mock(NativeEngine::class);
        $engine->shouldReceive('backtest')
            ->once()
            ->with($config)
            ->andReturn($response);
        $this->app->instance(NativeEngine::class, $engine);

        $this->assertSame($response, app(RunSpecificPairBacktestAction::class)->execute($config));
    }

    public function test_it_rejects_configuration_without_native_database_identifiers(): void
    {
        $engine = Mockery::mock(NativeEngine::class);
        $engine->shouldNotReceive('backtest');
        $this->app->instance(NativeEngine::class, $engine);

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

    public function test_it_delegates_persisted_runs_to_the_native_engine(): void
    {
        $config = $this->config(marketPairId: 42, timeframeTypeId: 7);
        $engine = Mockery::mock(NativeEngine::class);
        $engine->shouldReceive('backtest')
            ->once()
            ->with($config, 9001)
            ->andReturn($this->response([['signal' => 'none']]));
        $this->app->instance(NativeEngine::class, $engine);

        app(RunSpecificPairBacktestAction::class)->persist($config, 42, 9001);
    }

    public function test_it_rejects_a_native_result_without_evaluated_candles(): void
    {
        $config = $this->config(marketPairId: 42, timeframeTypeId: 7);
        $engine = Mockery::mock(NativeEngine::class);
        $engine->shouldReceive('backtest')
            ->once()
            ->with($config)
            ->andReturn($this->response([]));
        $this->app->instance(NativeEngine::class, $engine);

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

    public function test_it_accepts_evaluated_candles_when_no_strategy_decision_was_emitted(): void
    {
        $config = $this->config(marketPairId: 42, timeframeTypeId: 7);
        $response = $this->response([], 3);
        $engine = Mockery::mock(NativeEngine::class);
        $engine->shouldReceive('backtest')
            ->once()
            ->with($config)
            ->andReturn($response);
        $this->app->instance(NativeEngine::class, $engine);

        $this->assertSame([], app(RunSpecificPairBacktestAction::class)
            ->execute($config)['result']['results']);
    }

    public function test_it_translates_native_pair_validation_errors(): void
    {
        $config = $this->config(marketPairId: 42, timeframeTypeId: 7);
        $engine = Mockery::mock(NativeEngine::class);
        $engine->shouldReceive('backtest')
            ->once()
            ->with($config)
            ->andThrow(new InvalidCfdContractSpecification('invalid contract'));
        $this->app->instance(NativeEngine::class, $engine);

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
        $engine = Mockery::mock(NativeEngine::class);
        $engine->shouldReceive('backtest')
            ->once()
            ->with($config)
            ->andThrow(new NoMarketPriceData('No market price data.'));
        $this->app->instance(NativeEngine::class, $engine);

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

    /**
     * @param  list<array<string, mixed>>  $results
     * @return array{schema_version: int, execution_key: string, status: string, result: array<string, mixed>}
     */
    private function response(array $results, ?int $evaluatedCandleCount = null): array
    {
        return [
            'schema_version' => 1,
            'execution_key' => 'bt_test',
            'status' => 'completed',
            'result' => [
                'results' => $results,
                'evaluated_candle_count' => $evaluatedCandleCount ?? count($results),
            ],
        ];
    }
}
