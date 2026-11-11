<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Action;

use App\Feature\Backtest\Action\MarketTypeBacktests\RecordMarketTypeBacktestPairResultAction;
use App\Feature\Backtest\Job\RunMarketTypeBacktestPairJob;
use App\Feature\Backtest\Model\MarketTypeBacktestRun;
use App\Feature\Backtest\Repository\MarketTypeBacktestRunRepository;
use App\Feature\MarketPairs\Model\MarketPair;
use App\Feature\MarketPairs\Repository\MarketPairRepository;
use App\Feature\MarketTypes\Repository\MarketTypeRepository;
use App\Feature\Timeframes\Repository\TimeframeTypeRepository;
use DateTimeInterface;
use Illuminate\Contracts\Bus\Dispatcher;
use Illuminate\Support\Facades\DB;
use Illuminate\Support\Facades\Log;
use Illuminate\Validation\ValidationException;
use Throwable;

class InitiateMarketTypeBacktestAction
{
    public function __construct(
        private readonly Dispatcher $dispatcher,
        private readonly MarketPairRepository $marketPairs,
        private readonly MarketTypeRepository $marketTypes,
        private readonly TimeframeTypeRepository $timeframes,
        private readonly MarketTypeBacktestRunRepository $runs,
        private readonly RecordMarketTypeBacktestPairResultAction $recordResult,
    ) {}

    /**
     * @param  array<string, mixed>  $validated
     */
    public function execute(array $validated): MarketTypeBacktestRun
    {
        $this->ensureAsynchronousQueue();

        $marketTypeId = $validated['market_type_id'] === 'all'
            ? null
            : (int) $validated['market_type_id'];
        $marketTypeName = $marketTypeId === null
            ? 'All Categories'
            : $this->marketTypes->findOrFail($marketTypeId)->name;
        $timeframe = $this->timeframes->findOrFail((int) $validated['timeframe_type_id']);
        $configuration = $this->configurationForRun($validated, $timeframe->name);
        $excludedPairIds = array_map('intval', $validated['excluded_pair_ids'] ?? []);

        $run = $this->createRunWithEligiblePairs(
            $marketTypeId,
            $marketTypeName,
            $configuration,
            $excludedPairIds,
        );
        $this->dispatchPairRuns($run->id);

        return $this->runs->findOrFail($run->id);
    }

    /**
     * @param  array<string, mixed>  $validated
     */
    public function executeSinglePair(array $validated): MarketTypeBacktestRun
    {
        $this->ensureAsynchronousQueue();

        $timeframe = $this->timeframes->findOrFail((int) $validated['timeframe_type_id']);
        $pair = $this->marketPairs->eligibleForSpecificPairBacktest(
            (int) $validated['market_pair_id'],
            $timeframe->id,
            (string) $validated['from'],
            (string) $validated['to'],
        );
        if ($pair === null) {
            throw ValidationException::withMessages([
                'from' => 'No market price candles were found for this pair, timeframe, and date range.',
            ]);
        }

        $configuration = $this->configurationForRun($validated, $timeframe->name);
        $configuration['capital_mode'] = 'separate';
        $run = DB::transaction(function () use ($pair, $configuration): MarketTypeBacktestRun {
            $run = $this->runs->createRun([
                'market_type_id' => null,
                'market_type_name' => 'Single Pair · '.$pair->base.'/'.$pair->quote,
                'configuration' => $configuration,
                'total_pairs' => 1,
                'status' => 'running',
                'started_at' => now(),
            ]);
            $this->runs->createPendingPairRuns([
                $this->pendingPairRunRecord($run->id, $pair, now()),
            ]);

            return $run;
        });

        $this->dispatchPairRuns($run->id);

        return $this->runs->findOrFail($run->id);
    }

    private function ensureAsynchronousQueue(): void
    {
        $connection = config('queue.connections.'.config('queue.default'));
        if (($connection['driver'] ?? null) === 'sync') {
            throw ValidationException::withMessages([
                'test_type' => 'Backtests require an asynchronous queue connection. Configure database, Redis, SQS, or another asynchronous driver.',
            ]);
        }
    }

    /**
     * @param  array<string, mixed>  $validated
     * @return array<string, mixed>
     */
    private function configurationForRun(array $validated, string $timeframeName): array
    {
        $configuration = $validated;
        $configuration['timeframe_name'] = $timeframeName;
        unset(
            $configuration['market_pair_id'],
            $configuration['market_type_id'],
            $configuration['test_type'],
            $configuration['excluded_pair_ids'],
        );

        return $configuration;
    }

    /**
     * @param  array<string, mixed>  $configuration
     * @param  list<int>  $excludedPairIds
     */
    private function createRunWithEligiblePairs(
        ?int $marketTypeId,
        string $marketTypeName,
        array $configuration,
        array $excludedPairIds,
    ): MarketTypeBacktestRun {
        return DB::transaction(function () use ($marketTypeId, $marketTypeName, $configuration, $excludedPairIds): MarketTypeBacktestRun {
            $run = $this->runs->createRun([
                'market_type_id' => $marketTypeId,
                'market_type_name' => $marketTypeName,
                'configuration' => $configuration,
                'total_pairs' => 0,
                'status' => 'pending',
                'started_at' => now(),
            ]);

            $totalPairs = $this->createEligiblePairRuns($run->id, $marketTypeId, $configuration, $excludedPairIds);
            $this->runs->updateRun($run->id, [
                'total_pairs' => $totalPairs,
                'status' => $totalPairs === 0 ? 'completed' : 'running',
                'completed_at' => $totalPairs === 0 ? now() : null,
            ]);

            return $this->runs->findOrFail($run->id);
        });
    }

    /**
     * @param  array<string, mixed>  $configuration
     * @param  list<int>  $excludedPairIds
     */
    private function createEligiblePairRuns(
        int $runId,
        ?int $marketTypeId,
        array $configuration,
        array $excludedPairIds,
    ): int {
        $totalPairs = 0;
        $records = [];
        $eligiblePairs = $this->marketPairs->eligibleForMarketTypeBacktest(
            $marketTypeId,
            (int) $configuration['timeframe_type_id'],
            (string) $configuration['from'],
            (string) $configuration['to'],
            $excludedPairIds,
        );
        $batchTimestamp = now();

        foreach ($eligiblePairs as $pair) {
            $records[] = $this->pendingPairRunRecord($runId, $pair, $batchTimestamp);
            $totalPairs++;

            if (count($records) === 250) {
                $this->runs->createPendingPairRuns($records);
                $records = [];
                $batchTimestamp = now();
            }
        }
        $this->runs->createPendingPairRuns($records);

        return $totalPairs;
    }

    /**
     * @return array<string, mixed>
     */
    private function pendingPairRunRecord(
        int $runId,
        MarketPair $pair,
        DateTimeInterface $timestamp,
    ): array {
        return [
            'run_id' => $runId,
            'pair_id' => $pair->id,
            'pair_name' => $pair->base.'/'.$pair->quote,
            'status' => 'pending',
            'created_at' => $timestamp,
            'updated_at' => $timestamp,
        ];
    }

    private function dispatchPairRuns(int $runId): void
    {
        foreach ($this->runs->pendingPairRunIds($runId) as $pairRunId) {
            try {
                $this->dispatcher->dispatch(new RunMarketTypeBacktestPairJob($pairRunId));
            } catch (Throwable $exception) {
                Log::error('Market-type pair backtest job dispatch failed.', [
                    'market_type_backtest_run_id' => $runId,
                    'pair_run_id' => $pairRunId,
                    'exception_class' => $exception::class,
                    'exception_message' => $exception->getMessage(),
                    'exception' => $exception,
                ]);
                $this->recordResult->fail($pairRunId);
            }
        }
    }
}
