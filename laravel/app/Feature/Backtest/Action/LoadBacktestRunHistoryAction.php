<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Action;

use App\Feature\Backtest\Repository\MarketTypeBacktestRunRepository;
use Illuminate\Contracts\Pagination\LengthAwarePaginator;

class LoadBacktestRunHistoryAction
{
    public function __construct(
        private readonly MarketTypeBacktestRunRepository $runs,
    ) {}

    public function execute(): LengthAwarePaginator
    {
        return $this->runs->paginateRuns(25);
    }
}
