<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Action\MarketTypeBacktests;

use App\Feature\Backtest\Repository\MarketTypeBacktestRunRepository;
use Illuminate\Support\Facades\DB;

class RecordMarketTypeBacktestPairResultAction
{
    public function __construct(
        private readonly MarketTypeBacktestRunRepository $runs,
    ) {}

    public function fail(int $pairRunId): void
    {
        DB::transaction(function () use ($pairRunId): void {
            $pairRun = $this->runs->lockPairRunForUpdate($pairRunId);

            if (in_array($pairRun->status, ['succeeded', 'failed'], true)) {
                return;
            }

            $this->runs->updatePairRunResult(
                $pairRunId,
                'failed',
                null,
                'Backtest failed. Check application logs for details.',
            );

            $run = $this->runs->lockRunForUpdate($pairRun->run_id);
            $counts = $this->runs->pairRunCompletionCounts($run->id);

            if ($counts['terminal'] === $run->total_pairs) {
                $this->runs->updateRun($run->id, [
                    'status' => 'completed_with_failures',
                    'completed_at' => now(),
                ]);
            }
        });
    }
}
