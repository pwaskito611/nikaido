<?php

declare(strict_types=1);

namespace Tests\Unit\Platform\Native;

use App\Platform\Native\NativeEngine;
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
}
