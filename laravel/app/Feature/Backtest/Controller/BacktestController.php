<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Controller;

use App\Feature\Backtest\Action\DeleteAllBacktestRunHistoryAction;
use App\Feature\Backtest\Action\InitiateMarketTypeBacktestAction;
use App\Feature\Backtest\Action\LoadBacktestRunHistoryAction;
use App\Feature\Backtest\Action\LoadBacktestSetupPageAction;
use App\Feature\Backtest\Action\MarketTypeBacktests\LoadMarketTypeBacktestRunAction;
use App\Feature\Backtest\Action\RunSpecificPairBacktestAction;
use App\Feature\Backtest\Request\RunSpecificPairTestRequest;
use App\Feature\Backtest\Request\RunWorkbenchBacktestRequest;
use Illuminate\Http\JsonResponse;
use Illuminate\Http\RedirectResponse;
use Illuminate\View\View;

class BacktestController
{
    public function runSpecificPairTest(
        RunSpecificPairTestRequest $request,
        RunSpecificPairBacktestAction $runSpecificPairBacktest,
    ): JsonResponse {
        set_time_limit(0);

        return response()->json(
            $runSpecificPairBacktest->execute($request->toConfig()),
        );
    }

    public function createTest(LoadBacktestSetupPageAction $loadPage): View
    {
        return view('workbench.tests.create', $loadPage->execute());
    }

    public function runTest(
        RunWorkbenchBacktestRequest $request,
        InitiateMarketTypeBacktestAction $initiateMarketTypeBacktest,
    ): RedirectResponse {
        if ($request->validated('test_type') === 'market_type') {
            $run = $initiateMarketTypeBacktest->execute($request->validated());

            return redirect()->route('workbench.tests.market-type-runs.show', $run)
                ->with('status', 'Multi-pair backtest queued for '.$run->total_pairs.' market pair(s).');
        }

        $run = $initiateMarketTypeBacktest->executeSinglePair($request->validated());

        return redirect()->route('workbench.tests.market-type-runs.show', $run)
            ->with('status', 'Single-pair backtest queued for '.$run->market_type_name.'.');
    }

    public function marketTypeRun(int $marketTypeBacktestRun, LoadMarketTypeBacktestRunAction $loadRun): View
    {
        return view('workbench.tests.market-type-run', $loadRun->execute($marketTypeBacktestRun));
    }

    public function history(LoadBacktestRunHistoryAction $loadHistory): View
    {
        return view('workbench.tests.history', [
            'runs' => $loadHistory->execute(),
        ]);
    }

    public function deleteHistory(DeleteAllBacktestRunHistoryAction $deleteHistory): RedirectResponse
    {
        $deleted = $deleteHistory->execute();

        return redirect()->route('workbench.tests.history')
            ->with('status', "Deleted {$deleted} backtest run(s) and their pair results.");
    }
}
