<?php

declare(strict_types=1);

namespace Tests\Unit\Platform\Native;

use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Platform\Native\NativeEngine;
use DateTimeImmutable;
use Illuminate\Support\Facades\Log;
use Mockery;
use RuntimeException;
use Tests\TestCase;

class NativeEngineTest extends TestCase
{
    public function test_backtest_failure_logs_native_diagnostics_without_exposing_them_in_the_exception(): void
    {
        config([
            'database.default' => 'mysql',
            'database.connections.mysql' => [
                'driver' => 'mysql',
                'host' => '127.0.0.1',
                'username' => 'nikaido-test',
                'password' => 'invalid',
                'database' => 'nikaido-test',
                'port' => 3306,
            ],
            'native.control_plane' => base_path('laravel/tests/Fixtures/backtest-database-failure-control-plane.php'),
            'native.backtest_service' => PHP_BINARY,
        ]);
        Log::shouldReceive('error')
            ->once()
            ->with(
                'Native backtest service failure diagnostics.',
                Mockery::on(
                    static fn (array $context): bool => $context['pair_run_id'] === 123
                        && $context['error_code'] === 'database_failure'
                        && $context['diagnostic'] === 'Backtest database market-data query failed: fixture diagnostic.',
                ),
            );

        $this->expectException(RuntimeException::class);
        $this->expectExceptionMessage(
            'Backtest service failed (database_failure): The backtest database operation failed.',
        );

        (new NativeEngine)->backtest(
            new SpecificPairTestConfig(
                base: 'GBP',
                quote: 'CHF',
                from: new DateTimeImmutable('2026-10-09 00:00:00'),
                to: new DateTimeImmutable('2026-10-09 23:59:59'),
                activeFrom: false,
                activeUntil: false,
                timeframeTypeId: 1,
                marketPairId: 20,
            ),
            123,
        );
    }

    public function test_unknown_evaluation_operations_are_rejected_instead_of_routed_to_a_legacy_engine(): void
    {
        $this->expectException(\InvalidArgumentException::class);
        $this->expectExceptionMessage('Unsupported Rust evaluation operation: unsupported.');

        (new NativeEngine)->evaluate('unsupported', []);
    }

    public function test_it_runs_evaluation_workloads_through_the_json_cli_contract(): void
    {
        config([
            'native.control_plane' => base_path('laravel/tests/Fixtures/monte-carlo-control-plane.php'),
            'native.monte_carlo_service' => PHP_BINARY,
        ]);
        $result = (new NativeEngine)->evaluate('monte_carlo', [
            'trades' => [
                ['profit_loss' => 10.0, 'capital_at_open' => null],
                ['profit_loss' => -5.0, 'capital_at_open' => null],
            ],
            'simulation_count' => 8,
            'trades_per_simulation' => 2,
            'method' => 0,
            'risk_model' => 0,
            'initial_capital' => 100.0,
            'random_seed' => 43,
        ]);

        $this->assertCount(8, $result['equities']);
        $this->assertCount(8, $result['drawdowns']);
        $this->assertCount(8, $result['drawdownAmounts']);
        $this->assertEquals(array_fill(0, 8, 105.0), $result['equities']);
        $this->assertSame('monte-carlo', $result['service']);
        $this->assertSame(PHP_BINARY, $result['configured_service']);
    }

    public function test_persisted_pair_monte_carlo_uses_the_rust_monte_carlo_service(): void
    {
        config([
            'database.default' => 'mysql',
            'database.connections.mysql' => [
                'driver' => 'mysql',
                'host' => '127.0.0.1',
                'username' => 'nikaido-test',
                'password' => 'invalid',
                'database' => 'nikaido-test',
                'port' => 3306,
            ],
            'native.control_plane' => base_path('laravel/tests/Fixtures/persisted-monte-carlo-control-plane.php'),
            'native.monte_carlo_service' => PHP_BINARY,
        ]);
        $result = (new NativeEngine)->evaluate('persisted_pair_monte_carlo', [
            'run_id' => 42,
            'pair_run_id' => 43,
            'simulation_count' => 8,
            'trades_per_simulation' => 0,
            'method' => 1,
            'risk_model' => 0,
            'initial_capital' => 100.0,
            'drawdown_threshold_percent' => 15.0,
            'random_seed' => 43,
        ]);

        $this->assertSame('monte-carlo', $result['service']);
        $this->assertSame(PHP_BINARY, $result['configured_service']);
        $this->assertSame(2, $result['tradesPerSimulation']);
    }

    public function test_persisted_overall_monte_carlo_uses_the_rust_monte_carlo_service(): void
    {
        config([
            'database.default' => 'mysql',
            'database.connections.mysql' => [
                'driver' => 'mysql',
                'host' => '127.0.0.1',
                'username' => 'nikaido-test',
                'password' => 'invalid',
                'database' => 'nikaido-test',
                'port' => 3306,
            ],
            'native.control_plane' => base_path('laravel/tests/Fixtures/persisted-overall-monte-carlo-control-plane.php'),
            'native.monte_carlo_service' => PHP_BINARY,
        ]);
        $result = (new NativeEngine)->evaluate('persisted_overall_monte_carlo', [
            'run_id' => 42,
            'pair_run_id' => 0,
            'simulation_count' => 8,
            'trades_per_simulation' => 0,
            'method' => 1,
            'risk_model' => 0,
            'initial_capital' => 100.0,
            'drawdown_threshold_percent' => 15.0,
            'random_seed' => 43,
            'configuration_json' => '{"capital_mode":"shared"}',
            'market_type_name' => 'Forex',
        ]);

        $this->assertSame('monte-carlo', $result['service']);
        $this->assertSame(PHP_BINARY, $result['configured_service']);
        $this->assertSame(2, $result['tradesPerSimulation']);
    }

    public function test_monte_carlo_success_response_crosses_the_built_control_plane_and_service(): void
    {
        $rustSuffix = PHP_OS_FAMILY === 'Windows' ? '.exe' : '';
        $controlPlane = base_path('native/control-plane/target/release/control-plane'.$rustSuffix);
        $service = base_path('native/modules/evaluation/monte-carlo/target/release/monte-carlo'.$rustSuffix);
        if (! is_executable($controlPlane) || ! is_executable($service)) {
            $this->markTestSkipped('Build Rust services with php artisan nikaido:build first.');
        }

        config([
            'native.control_plane' => $controlPlane,
            'native.monte_carlo_service' => $service,
        ]);
        $result = (new NativeEngine)->evaluate('monte_carlo', [
            'trades' => [
                ['profit_loss' => 10.0, 'capital_at_open' => null],
            ],
            'simulation_count' => 8,
            'trades_per_simulation' => 1,
            'method' => 0,
            'risk_model' => 0,
            'initial_capital' => 100.0,
            'random_seed' => 43,
        ]);

        $this->assertSame(array_fill(0, 8, 110.0), $result['equities']);
        $this->assertCount(8, $result['drawdowns']);
        $this->assertCount(8, $result['drawdownAmounts']);
    }

    public function test_persisted_overall_request_crosses_the_built_control_plane_and_service(): void
    {
        $rustSuffix = PHP_OS_FAMILY === 'Windows' ? '.exe' : '';
        $controlPlane = base_path('native/control-plane/target/release/control-plane'.$rustSuffix);
        $service = base_path('native/modules/evaluation/monte-carlo/target/release/monte-carlo'.$rustSuffix);
        if (! is_executable($controlPlane) || ! is_executable($service)) {
            $this->markTestSkipped('Build Rust services with php artisan nikaido:build first.');
        }

        config([
            'database.default' => 'mysql',
            'database.connections.mysql' => [
                'driver' => 'mysql',
                'host' => '127.0.0.1',
                'username' => 'nikaido-test',
                'password' => 'invalid',
                'database' => 'nikaido-test',
                'port' => 3306,
            ],
            'native.control_plane' => $controlPlane,
            'native.monte_carlo_service' => $service,
        ]);

        try {
            (new NativeEngine)->evaluate('persisted_overall_monte_carlo', [
                'run_id' => 0,
                'pair_run_id' => 0,
                'simulation_count' => 8,
                'trades_per_simulation' => 0,
                'method' => 1,
                'risk_model' => 0,
                'initial_capital' => 100.0,
                'drawdown_threshold_percent' => 15.0,
                'random_seed' => 43,
                'configuration_json' => '{"capital_mode":"shared"}',
                'market_type_name' => 'Forex',
            ]);
            $this->fail('Invalid persisted identifiers should be rejected by the Rust service.');
        } catch (RuntimeException $exception) {
            $this->assertSame(
                'Native evaluation failed (invalid_configuration): The persisted overall Monte Carlo request is invalid.',
                $exception->getMessage(),
            );
        }
    }

    public function test_persisted_evaluation_page_uses_its_rust_control_plane_service(): void
    {
        config([
            'database.default' => 'mysql',
            'database.connections.mysql' => [
                'driver' => 'mysql',
                'host' => '127.0.0.1',
                'username' => 'nikaido-test',
                'password' => 'invalid',
                'database' => 'nikaido-test',
                'port' => 1,
            ],
            'native.control_plane' => base_path('laravel/tests/Fixtures/persisted-evaluation-page-control-plane.php'),
            'native.persisted_evaluation_page_service' => PHP_BINARY,
        ]);

        $page = (new NativeEngine)->evaluate('evaluation_page', [
            'run_id' => 42,
            'pair_run_id' => 43,
            'page' => 1,
            'page_size' => 10,
            'cluster_count' => 0,
            'selected_cluster' => 1,
            'configuration_json' => '{}',
            'market_type_name' => '',
        ]);

        $this->assertSame(PHP_BINARY, $page['configured_service']);
        $this->assertSame('persisted-evaluation-page', $page['service']);
    }

    public function test_persisted_evaluation_results_use_their_rust_control_plane_service(): void
    {
        config([
            'database.default' => 'mysql',
            'database.connections.mysql' => [
                'driver' => 'mysql',
                'host' => '127.0.0.1',
                'username' => 'nikaido-test',
                'password' => 'invalid',
                'database' => 'nikaido-test',
                'port' => 3306,
            ],
            'native.control_plane' => base_path('laravel/tests/Fixtures/persisted-evaluation-results-control-plane.php'),
            'native.persisted_evaluation_results_service' => PHP_BINARY,
        ]);

        $results = (new NativeEngine)->evaluate('persisted_evaluation_results', [
            'run_id' => 42,
            'pair_run_id' => 43,
        ]);

        $this->assertSame(PHP_BINARY, $results['configured_service']);
        $this->assertSame('persisted-evaluation-results', $results['service']);
        $this->assertSame('EUR/USD', $results['pair_runs'][0]['pair_name']);
    }

    public function test_session_evaluation_page_uses_the_rust_control_plane_without_database_credentials(): void
    {
        $resultJson = json_encode([
            'initial_capital' => 100.0,
            'ending_capital' => 100.0,
            'pair' => 'EUR/USD',
            'results' => [],
            'order_history' => [],
        ], JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION);
        config([
            'native.control_plane' => base_path('laravel/tests/Fixtures/evaluation-control-plane.php'),
            'native.evaluation_service' => PHP_BINARY,
        ]);
        $page = (new NativeEngine)->evaluate('session_evaluation_page', [
            'result_json' => $resultJson,
            'page' => 1,
            'page_size' => 10,
            'cluster_count' => 0,
            'selected_cluster' => 1,
        ]);
        $this->assertSame(0, $page['order_count']);
        $this->assertSame('evaluation', $page['service']);
        $this->assertSame(PHP_BINARY, $page['configured_service']);
    }

    public function test_performance_metrics_uses_its_rust_control_plane_service(): void
    {
        config([
            'native.control_plane' => base_path('laravel/tests/Fixtures/performance-metrics-control-plane.php'),
            'native.performance_metrics_service' => PHP_BINARY,
        ]);
        $metrics = (new NativeEngine)->evaluate('performance_metrics', [
            'initial_capital' => 100.0,
            'trades' => [[
                'profit_loss' => 10.0,
                'has_profit_loss' => true,
                'is_closed' => true,
                'portfolio_entry_rejected' => false,
            ]],
            'movements' => [[
                'timestamp_micros' => 1,
                'order_index' => 0,
                'fill_index' => 0,
                'capital_after' => 100.0,
                'portfolio_entry_rejected' => false,
            ]],
        ]);

        $this->assertSame(PHP_BINARY, $metrics['configured_service']);
        $this->assertSame('performance-metrics', $metrics['service']);
        $this->assertSame(INF, $metrics['profitFactor']);
        $this->assertArrayNotHasKey('hasProfitFactor', $metrics);
    }

    public function test_persisted_pair_metrics_passes_resolved_database_config_to_its_rust_service(): void
    {
        config([
            'database.default' => 'mysql',
            'database.connections.mysql' => [
                'driver' => 'mysql',
                'host' => '127.0.0.1',
                'username' => 'nikaido-test',
                'password' => 'test-only',
                'database' => 'nikaido-test',
                'port' => 3306,
            ],
            'native.control_plane' => base_path('laravel/tests/Fixtures/persisted-pair-metrics-control-plane.php'),
            'native.persisted_pair_metrics_service' => PHP_BINARY,
        ]);
        $metrics = (new NativeEngine)->evaluate('persisted_pair_metrics', [
            'run_id' => 42,
            'pair_run_id' => 43,
        ]);

        $this->assertSame(PHP_BINARY, $metrics['configured_service']);
        $this->assertSame('persisted-pair-metrics', $metrics['service']);
        $this->assertSame(4, $metrics['closedTradeCount']);
        $this->assertSame(10.0, $metrics['averageDrawdownPercent']);
        $this->assertArrayNotHasKey('hasProfitFactor', $metrics);
    }

    public function test_persisted_spread_stress_uses_its_rust_service_without_database_credentials(): void
    {
        config([
            'native.control_plane' => base_path('laravel/tests/Fixtures/persisted-spread-stress-control-plane.php'),
            'native.persisted_spread_stress_service' => PHP_BINARY,
        ]);
        $spread = (new NativeEngine)->evaluate('persisted_spread_stress', [
            'result_json' => '{"result":{"pair":"EUR/USD","results":[],"order_history":[]}}',
            'addition_pips' => 1.0,
            'synthetic' => true,
            'output_capacity_limit' => 4096,
        ]);

        $this->assertSame(PHP_BINARY, $spread['configured_service']);
        $this->assertSame('persisted-spread-stress', $spread['service']);
        $this->assertTrue($spread['synthetic']);
        $this->assertSame(0, $spread['trades_with_observed_spread']);
    }

    public function test_persisted_stress_metrics_uses_its_rust_service_without_database_credentials(): void
    {
        config([
            'native.control_plane' => base_path('laravel/tests/Fixtures/persisted-stress-metrics-control-plane.php'),
            'native.persisted_stress_metrics_service' => PHP_BINARY,
        ]);
        $metrics = (new NativeEngine)->evaluate('persisted_stress', [
            'result_json' => '{"initial_capital":1000.0,"order_history":[]}',
            'stress_parameter' => 0.0,
        ]);

        $this->assertSame(PHP_BINARY, $metrics['configured_service']);
        $this->assertSame('persisted-stress-metrics', $metrics['service']);
        $this->assertCount(25, $metrics['baseline']['values']);
        $this->assertSame(0.0, $metrics['scenario']['values'][0]);
    }

    public function test_persisted_overall_evaluation_passes_database_config_to_its_rust_service(): void
    {
        config([
            'database.default' => 'mysql',
            'database.connections.mysql' => [
                'driver' => 'mysql',
                'host' => '127.0.0.1',
                'username' => 'nikaido-test',
                'password' => 'test-only',
                'database' => 'nikaido-test',
                'port' => 3306,
            ],
            'native.control_plane' => base_path('laravel/tests/Fixtures/persisted-overall-evaluation-control-plane.php'),
            'native.persisted_overall_evaluation_service' => PHP_BINARY,
        ]);
        $evaluation = (new NativeEngine)->evaluate('persisted_overall_evaluation', [
            'run_id' => 42,
            'configuration_json' => '{"initial_capital":1000}',
            'market_type_name' => 'Forex',
            'include_decisions' => false,
        ]);

        $this->assertSame(PHP_BINARY, $evaluation['configured_service']);
        $this->assertSame('persisted-overall-evaluation', $evaluation['service']);
        $this->assertSame(2, $evaluation['successful_pair_count']);
        $this->assertSame(INF, $evaluation['performance_metrics']['profitFactor']);
        $this->assertArrayNotHasKey('hasProfitFactor', $evaluation['performance_metrics']);
    }
}
