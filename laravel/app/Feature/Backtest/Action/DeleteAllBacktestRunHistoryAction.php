<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Action;

use App\Feature\Backtest\Repository\MarketTypeBacktestRunRepository;

class DeleteAllBacktestRunHistoryAction
{
    public function __construct(
        private readonly MarketTypeBacktestRunRepository $runs,
    ) {}

    public function execute(): int
    {
        return $this->runs->deleteAllRuns();
    }
}
