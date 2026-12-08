<?php

declare(strict_types=1);

namespace Tests\Feature;

use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Platform\Native\NativeEngine;
use DateTimeImmutable;
use Tests\TestCase;

class BacktestCliRoutingFeatureTest extends TestCase
{
    public function test_backtest_uses_the_control_plane_and_configures_the_rust_service(): void
    {
        $service = PHP_BINARY;
        config([
            'native.control_plane' => base_path('laravel/tests/Fixtures/backtest-control-plane.php'),
            'native.backtest_service' => $service,
            'database.default' => 'mysql',
            'database.connections.mysql' => [
                'driver' => 'mysql',
                'host' => '127.0.0.1',
                'username' => 'test',
                'password' => 'test',
                'database' => 'test',
                'port' => 3306,
            ],
        ]);
        $config = new SpecificPairTestConfig(
            base: 'EUR',
            quote: 'USD',
            from: new DateTimeImmutable('2026-10-09 00:00:00'),
            to: new DateTimeImmutable('2026-10-09 23:59:59'),
            activeFrom: false,
            activeUntil: false,
            marketPairId: 42,
            timeframeTypeId: 7,
        );

        $response = (new NativeEngine)->backtest($config);

        $this->assertSame('backtest', $response['result']['service']);
        $this->assertSame('--key', $response['result']['key_option']);
        $this->assertSame('--config', $response['result']['config_option']);
        $this->assertSame($service, $response['result']['configured_service']);
        $this->assertMatchesRegularExpression('/^bt_[a-f0-9]{32}$/', $response['execution_key']);
    }
}
