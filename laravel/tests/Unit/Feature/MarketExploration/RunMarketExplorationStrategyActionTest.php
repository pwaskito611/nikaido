<?php

declare(strict_types=1);

namespace Tests\Unit\Feature\MarketExploration;

use App\Feature\Backtest\Action\RunSpecificPairBacktestAction;
use App\Feature\MarketExploration\Action\RunMarketExplorationStrategyAction;
use App\Feature\MarketPairs\Model\MarketPair;
use App\Feature\MarketPairs\Repository\MarketPairRepository;
use Mockery;
use Tests\TestCase;

class RunMarketExplorationStrategyActionTest extends TestCase
{
    protected function tearDown(): void
    {
        Mockery::close();

        parent::tearDown();
    }

    public function test_it_summarizes_filled_winning_losing_and_open_trades(): void
    {
        $pair = new MarketPair(['base' => 'EUR', 'quote' => 'USD']);
        $pair->setAttribute('id', 7);
        $marketPairs = Mockery::mock(MarketPairRepository::class);
        $marketPairs->shouldReceive('findOrFail')->once()->with(7)->andReturn($pair);

        $orders = [
            $this->order('long', 1.0, 'filled', 10.0),
            $this->order('short', 1.0, 'filled', -10.0),
            $this->order('long', 1.0, 'open', 5.0),
            $this->order('short', 0.0, 'open', 0.0),
        ];
        $runBacktest = Mockery::mock(RunSpecificPairBacktestAction::class);
        $runBacktest->shouldReceive('execute')->once()->andReturn([
            'schema_version' => 1,
            'execution_key' => 'bt_test',
            'status' => 'completed',
            'result' => [
                'order_history' => $orders,
            ],
        ]);

        $result = (new RunMarketExplorationStrategyAction($marketPairs, $runBacktest))
            ->execute(7, 2, '2026-10-10', '2026-10-11');

        $this->assertSame([
            'trades' => 3,
            'wins' => 1,
            'losses' => 1,
            'closed_trades' => 2,
        ], $result['summary']);
        $this->assertSame(['long', 'short', 'long'], array_column($result['trades'], 'signal'));
        $this->assertCount(1, $result['trades'][0]['entry_fills']);
        $this->assertCount(1, $result['trades'][0]['exit_fills']);
        $this->assertCount(1, $result['trades'][2]['exit_fills']);
    }

    private function order(string $signal, float $filledQuantity, string $exitStatus, float $profitLoss): array
    {
        return [
            'signal' => $signal,
            'position_size' => $filledQuantity,
            'close_date' => $exitStatus === 'filled' ? '2026-10-10 11:00:00' : null,
            'realized_profit_loss' => $profitLoss,
            'entry_fills' => $filledQuantity > 0 ? [['quantity' => $filledQuantity]] : [],
            'exit_fills' => match ($exitStatus) {
                'filled' => [['quantity' => $filledQuantity]],
                'open' => $filledQuantity > 0 ? [['quantity' => $filledQuantity / 2]] : [],
                default => [],
            },
        ];
    }
}
