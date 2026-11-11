<?php

declare(strict_types=1);

namespace App\Feature\CashFlows\Repository;

use App\Feature\CashFlows\Model\MarketPairCashFlow;
use Illuminate\Contracts\Pagination\LengthAwarePaginator;
use Illuminate\Support\Facades\DB;

class MarketPairCashFlowRepository
{
    public function paginate(?int $marketPairId = null, int $perPage = 25): LengthAwarePaginator
    {
        return MarketPairCashFlow::query()
            ->where('event_type', 'dividend_adjustment')
            ->with('marketPair')
            ->when($marketPairId !== null, fn ($query) => $query->where('market_pair_id', $marketPairId))
            ->orderByDesc('available_at')
            ->orderByDesc('id')
            ->paginate($perPage)
            ->withQueryString();
    }

    public function findOrFail(int $id): MarketPairCashFlow
    {
        return MarketPairCashFlow::query()
            ->where('event_type', 'dividend_adjustment')
            ->with('marketPair')
            ->findOrFail($id);
    }

    public function findForPairOrFail(int $pairId, int $id): MarketPairCashFlow
    {
        return MarketPairCashFlow::query()
            ->where('event_type', 'dividend_adjustment')
            ->where('market_pair_id', $pairId)
            ->findOrFail($id);
    }

    public function create(array $attributes): MarketPairCashFlow
    {
        return MarketPairCashFlow::query()->create($attributes);
    }

    public function update(int $id, array $attributes): MarketPairCashFlow
    {
        $cashFlow = MarketPairCashFlow::query()->findOrFail($id);
        $cashFlow->update($attributes);

        return $cashFlow;
    }

    public function delete(int $id): void
    {
        MarketPairCashFlow::query()->findOrFail($id)->delete();
    }

    /**
     * @param  list<array<string, mixed>>  $events
     * @return array{imported: int, inserted: int, updated: int}
     */
    public function import(int $marketPairId, array $events): array
    {
        return DB::transaction(function () use ($marketPairId, $events): array {
            $inserted = 0;
            $updated = 0;

            foreach ($events as $event) {
                $existing = isset($event['external_id'])
                    ? MarketPairCashFlow::query()
                        ->where('market_pair_id', $marketPairId)
                        ->where('external_id', $event['external_id'])
                        ->first()
                    : MarketPairCashFlow::query()
                        ->where('market_pair_id', $marketPairId)
                        ->where('event_type', $event['event_type'])
                        ->where('amount_per_unit', $event['amount_per_unit'])
                        ->where('announced_at', $event['announced_at'])
                        ->where('available_at', $event['available_at'])
                        ->where('ex_date', $event['ex_date'])
                        ->where('record_date', $event['record_date'])
                        ->where('payable_at', $event['payable_at'])
                        ->where('source', $event['source'])
                        ->first();

                if ($existing === null) {
                    MarketPairCashFlow::query()->create([
                        'market_pair_id' => $marketPairId,
                        ...$event,
                    ]);
                    $inserted++;

                    continue;
                }

                $existing->update($event);
                $updated++;
            }

            return ['imported' => count($events), 'inserted' => $inserted, 'updated' => $updated];
        });
    }

    public function hasForMarketPair(int $marketPairId): bool
    {
        return MarketPairCashFlow::query()->where('market_pair_id', $marketPairId)->exists();
    }
}
