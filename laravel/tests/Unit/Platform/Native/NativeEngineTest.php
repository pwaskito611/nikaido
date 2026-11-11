<?php

declare(strict_types=1);

namespace Tests\Unit\Platform\Native;

use App\Platform\Native\NativeEngine;
use RuntimeException;
use Tests\TestCase;

class NativeEngineTest extends TestCase
{
    public function test_it_runs_evaluation_workloads_through_the_json_cli_contract(): void
    {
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
    }

    public function test_persisted_evaluation_reads_database_credentials_from_the_cli_envelope(): void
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
        ]);

        try {
            (new NativeEngine)->evaluate('evaluation_page', ['invalid' => true]);
            $this->fail('An evaluation page requires a run ID.');
        } catch (RuntimeException $exception) {
            $this->assertStringContainsString(
                'Missing API input field: run_id',
                $exception->getMessage(),
            );
            $this->assertStringNotContainsString(
                'Missing API input field: database',
                $exception->getMessage(),
            );
        }
    }

    public function test_session_evaluation_uses_native_operations_without_database_credentials(): void
    {
        $resultJson = json_encode([
            'initial_capital' => 100.0,
            'ending_capital' => 100.0,
            'pair' => 'EUR/USD',
            'results' => [],
            'order_history' => [],
        ], JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION);
        $page = (new NativeEngine)->evaluate('session_evaluation_page', [
            'result_json' => $resultJson,
            'page' => 1,
            'page_size' => 10,
            'cluster_count' => 0,
            'selected_cluster' => 1,
        ]);
        $stress = (new NativeEngine)->evaluate('session_stress', [
            'result_json' => $resultJson,
            'stress_parameter' => 0.0,
        ]);
        $spread = (new NativeEngine)->evaluate('session_spread_stress', [
            'result_json' => $resultJson,
            'addition_pips' => 1.0,
            'synthetic' => true,
            'output_capacity_limit' => 4096,
        ]);

        $this->assertSame(0, $page['order_count']);
        $this->assertSame(0, $stress['baseline']['values'][0]);
        $this->assertTrue($spread['synthetic']);
        $this->assertSame(0, $spread['trades_with_observed_spread']);
    }
}
