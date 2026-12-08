<?php

declare(strict_types=1);

namespace App\Feature\Evaluation\Repository;

use Illuminate\Database\Query\Builder;
use Illuminate\Support\Facades\DB;

class NormalizedOverallEvaluationPageRepository
{
    /**
     * @return array{data: list<array<string, mixed>>, total: int, per_page: int, current_page: int}
     */
    public function orders(int $runId, int $page, int $perPage): array
    {
        $paginator = DB::table('market_type_backtest_order_history as order_history')
            ->join(
                'market_type_backtest_pair_run as pair_run',
                'pair_run.id',
                '=',
                'order_history.pair_run_id',
            )
            ->where('pair_run.run_id', $runId)
            ->orderByRaw('CASE WHEN order_history.close_date IS NULL THEN 1 ELSE 0 END')
            ->orderBy('order_history.close_date')
            ->orderBy('pair_run.pair_name')
            ->orderBy('order_history.order_key')
            ->paginate($perPage, ['order_history.*', 'pair_run.pair_name'], 'page', $page);

        $rows = $paginator->items();
        $orderIds = array_map(static fn (object $row): int => (int) $row->id, $rows);
        $fills = $this->fills($orderIds);
        $costs = $this->costs($orderIds);
        $observations = $this->observations($orderIds);

        return [
            'data' => array_map(
                fn (object $row): array => $this->order(
                    $row,
                    $fills[(int) $row->id] ?? [],
                    $costs['orders'][(int) $row->id] ?? [],
                    $costs['fills'],
                    $observations[(int) $row->id] ?? [],
                ),
                $rows,
            ),
            'total' => $paginator->total(),
            'per_page' => $paginator->perPage(),
            'current_page' => $paginator->currentPage(),
        ];
    }

    /**
     * @return array{data: list<array<string, mixed>>, total: int, per_page: int, current_page: int}
     */
    public function decisions(int $runId, int $page, int $perPage): array
    {
        $paginator = DB::table('market_type_backtest_decision as decision')
            ->join(
                'market_type_backtest_pair_run as pair_run',
                'pair_run.id',
                '=',
                'decision.pair_run_id',
            )
            ->where('pair_run.run_id', $runId)
            ->where('decision.signal', '<>', 'none')
            ->orderBy('decision.candle_at')
            ->orderBy('pair_run.pair_name')
            ->orderBy('decision.id')
            ->paginate($perPage, ['decision.*', 'pair_run.pair_name'], 'page', $page);

        return [
            'data' => array_map(
                fn (object $row): array => $this->decision($row),
                $paginator->items(),
            ),
            'total' => $paginator->total(),
            'per_page' => $paginator->perPage(),
            'current_page' => $paginator->currentPage(),
        ];
    }

    /**
     * @return array{data: list<array<string, mixed>>, total: int, per_page: int, current_page: int}
     */
    public function rejectedOrders(int $runId, int $page, int $perPage): array
    {
        $paginator = $this->rejectionQuery($runId)
            ->orderBy('rejected.date')
            ->orderBy('rejected.pair')
            ->orderBy('rejected.source')
            ->paginate($perPage, ['rejected.*'], 'page', $page);

        return [
            'data' => array_map(
                static fn (object $row): array => (array) $row,
                $paginator->items(),
            ),
            'total' => $paginator->total(),
            'per_page' => $paginator->perPage(),
            'current_page' => $paginator->currentPage(),
        ];
    }

    public function evaluatedCandleCount(int $runId): int
    {
        $storedCount = DB::table('market_type_backtest_pair_summary as summary')
            ->join(
                'market_type_backtest_pair_run as pair_run',
                'pair_run.id',
                '=',
                'summary.pair_run_id',
            )
            ->where('pair_run.run_id', $runId)
            ->sum('summary.evaluated_candle_count');

        if ($storedCount > 0) {
            return (int) $storedCount;
        }

        $candles = DB::table('market_type_backtest_decision as decision')
            ->join(
                'market_type_backtest_pair_run as pair_run',
                'pair_run.id',
                '=',
                'decision.pair_run_id',
            )
            ->where('pair_run.run_id', $runId)
            ->select('decision.pair_id', 'decision.candle_id')
            ->distinct();

        return DB::query()->fromSub($candles, 'candles')->count();
    }

    public function engineRejectedOrderCount(int $runId): int
    {
        return DB::table('market_type_backtest_decision as decision')
            ->join(
                'market_type_backtest_pair_run as pair_run',
                'pair_run.id',
                '=',
                'decision.pair_run_id',
            )
            ->where('pair_run.run_id', $runId)
            ->where('decision.entry_order_status', 'rejected')
            ->count();
    }

    public function sharedRejectedOrderCount(int $runId): int
    {
        return DB::table('market_type_backtest_order_history as order_history')
            ->join(
                'market_type_backtest_pair_run as pair_run',
                'pair_run.id',
                '=',
                'order_history.pair_run_id',
            )
            ->where('pair_run.run_id', $runId)
            ->where('order_history.portfolio_entry_rejected', true)
            ->count();
    }

    private function rejectionQuery(int $runId): Builder
    {
        $engineRejections = DB::table('market_type_backtest_decision as decision')
            ->join(
                'market_type_backtest_pair_run as pair_run',
                'pair_run.id',
                '=',
                'decision.pair_run_id',
            )
            ->where('pair_run.run_id', $runId)
            ->where('decision.entry_order_status', 'rejected')
            ->selectRaw(
                'pair_run.pair_name AS pair, NULL AS order_id, decision.candle_at AS date, '.
                'decision.`signal`, decision.quantity, decision.quantity_unit, '.
                "COALESCE(decision.entry_rejection_reason, 'engine_rejected') AS reason, ".
                "'engine' AS source",
            );

        $sharedRejections = DB::table('market_type_backtest_order_history as order_history')
            ->join(
                'market_type_backtest_pair_run as pair_run',
                'pair_run.id',
                '=',
                'order_history.pair_run_id',
            )
            ->where('pair_run.run_id', $runId)
            ->where('order_history.portfolio_entry_rejected', true)
            ->selectRaw(
                'pair_run.pair_name AS pair, order_history.order_key AS order_id, '.
                'order_history.open_date AS date, order_history.`signal`, '.
                'order_history.requested_position_size AS quantity, order_history.quantity_unit, '.
                'COALESCE(order_history.portfolio_rejection_reason, order_history.close_reason, '.
                "'shared_capital_rejected') AS reason, 'shared_portfolio' AS source",
            );

        return DB::query()->fromSub($engineRejections->unionAll($sharedRejections), 'rejected');
    }

    /**
     * @param  list<int>  $orderIds
     * @return array<int, array{entry_fills: list<array<string, mixed>>, exit_fills: list<array<string, mixed>>}>
     */
    private function fills(array $orderIds): array
    {
        if ($orderIds === []) {
            return [];
        }

        $rows = DB::table('market_type_backtest_order_fill')
            ->whereIn('order_history_id', $orderIds)
            ->orderBy('order_history_id')
            ->orderBy('side')
            ->orderBy('fill_index')
            ->get();
        $result = [];
        foreach ($rows as $row) {
            $key = (int) $row->order_history_id;
            $side = $row->side === 'entry' ? 'entry_fills' : 'exit_fills';
            $result[$key][$side][] = [
                'quantity' => $row->quantity,
                'price' => $row->price,
                'date' => $row->filled_at,
                'source' => $row->source,
                'requested_quantity' => $row->requested_quantity,
                'remaining_quantity' => $row->remaining_quantity,
                'fill_ratio' => $row->fill_ratio,
                'status' => $row->status,
                'gross_profit_loss' => $row->gross_profit_loss,
                'profit_loss' => $row->profit_loss,
                'capital_after' => $row->capital_after,
                'reason' => $row->reason,
                '_fill_id' => (int) $row->id,
            ];
        }

        foreach ($result as &$orderFills) {
            $orderFills['entry_fills'] ??= [];
            $orderFills['exit_fills'] ??= [];
        }
        unset($orderFills);

        return $result;
    }

    /**
     * @param  list<int>  $orderIds
     * @return array{orders: array<int, array<string, float>>, fills: array<int, array<string, float>>}
     */
    private function costs(array $orderIds): array
    {
        if ($orderIds === []) {
            return ['orders' => [], 'fills' => []];
        }

        $rows = DB::table('market_type_backtest_trade_cost')
            ->whereIn('order_history_id', $orderIds)
            ->get();
        $costs = ['orders' => [], 'fills' => []];
        foreach ($rows as $row) {
            if ($row->order_fill_id === null) {
                $costs['orders'][(int) $row->order_history_id][$row->component] = (float) $row->amount;

                continue;
            }
            $costs['fills'][(int) $row->order_fill_id][$row->component] = (float) $row->amount;
        }

        return $costs;
    }

    /**
     * @param  list<int>  $orderIds
     * @return array<int, array<string, array<string, mixed>>>
     */
    private function observations(array $orderIds): array
    {
        if ($orderIds === []) {
            return [];
        }

        $rows = DB::table('market_type_backtest_order_observation')
            ->whereIn('order_history_id', $orderIds)
            ->get();
        $observations = [];
        foreach ($rows as $row) {
            $observations[(int) $row->order_history_id][$row->observation_type] = [
                'price' => (float) $row->price,
                'date' => $row->observed_at,
                'source' => $row->source,
                'distance' => $this->optionalFloat($row->distance),
            ];
        }

        return $observations;
    }

    /**
     * @param  array{entry_fills: list<array<string, mixed>>, exit_fills: list<array<string, mixed>>}  $fills
     * @param  array<string, float>  $orderCosts
     * @param  array<int, array<string, float>>  $fillCosts
     * @param  array<string, array<string, mixed>>  $observations
     * @return array<string, mixed>
     */
    private function order(
        object $row,
        array $fills,
        array $orderCosts,
        array $fillCosts,
        array $observations,
    ): array {
        $fills += ['entry_fills' => [], 'exit_fills' => []];
        foreach (['entry_fills', 'exit_fills'] as $side) {
            foreach ($fills[$side] as &$fill) {
                $fill['trade_costs'] = $fillCosts[$fill['_fill_id']] ?? [];
                unset($fill['_fill_id']);
            }
            unset($fill);
        }

        return [
            'id' => (int) $row->order_key,
            'pair' => $row->pair_name,
            'signal' => $row->signal,
            'open_date' => $row->open_date,
            'close_date' => $row->close_date,
            'entry_price' => $row->entry_price,
            'entry_price_source' => $row->entry_price_source,
            'entry_order_type' => $row->entry_order_type,
            'entry_status' => $row->entry_status,
            'exit_status' => $row->exit_status,
            'requested_entry_price' => $row->requested_entry_price,
            'requested_initial_margin' => $row->requested_initial_margin,
            'decision_date' => $row->decision_date,
            'stop_loss' => $row->stop_loss,
            'take_profit' => $row->take_profit,
            'close_reason' => $row->close_reason,
            'close_price' => $row->close_price,
            'strategy_quantity' => $row->strategy_quantity,
            'quantity_unit' => $row->quantity_unit,
            'quantity_multiplier' => $row->quantity_multiplier,
            'pnl_multiplier' => $row->pnl_multiplier,
            'risk_amount' => $row->risk_amount,
            'requested_risk_amount' => $row->requested_risk_amount,
            'position_size' => $row->position_size,
            'requested_position_size' => $row->requested_position_size,
            'remaining_entry_quantity' => $row->remaining_entry_quantity,
            'remaining_position_size' => $row->remaining_position_size,
            'closed_position_size' => $row->closed_position_size,
            'cancelled_entry_quantity' => $row->cancelled_entry_quantity,
            'cancelled_exit_quantity' => $row->cancelled_exit_quantity,
            'entry_fills' => $fills['entry_fills'],
            'exit_fills' => $fills['exit_fills'],
            'trade_costs' => $orderCosts,
            'realized_profit_loss' => $row->realized_profit_loss,
            'gross_realized_profit_loss' => $row->gross_realized_profit_loss ?? null,
            'capital_at_open' => $row->capital_at_open,
            'profit_loss' => $row->profit_loss,
            'capital_after_close' => $row->capital_after_close,
            'portfolio_entry_rejected' => (bool) $row->portfolio_entry_rejected,
            'portfolio_allocation_factor' => $row->portfolio_allocation_factor,
            'portfolio_requested_risk_amount' => $row->portfolio_requested_risk_amount,
            'portfolio_allocated_risk_amount' => $row->portfolio_allocated_risk_amount,
            'portfolio_rejection_reason' => $row->portfolio_rejection_reason,
            'entry_spread' => $this->optionalFloat($row->entry_spread),
            'minimum_spread' => $this->optionalFloat($row->minimum_spread),
            'maximum_spread' => $this->optionalFloat($row->maximum_spread),
            'has_observed_spread' => $row->has_observed_spread === null
                ? null
                : (bool) $row->has_observed_spread,
            'closest_to_stop_loss' => $observations['closest_to_stop_loss'] ?? null,
            'closest_to_take_profit' => $observations['closest_to_take_profit'] ?? null,
            'adverse_extreme' => $observations['adverse_extreme'] ?? null,
            'favorable_extreme' => $observations['favorable_extreme'] ?? null,
        ];
    }

    /**
     * @return array<string, mixed>
     */
    private function decision(object $row): array
    {
        return [
            'pair' => $row->pair_name,
            'candle' => [
                'id' => (int) $row->candle_id,
                'pair_id' => (int) $row->pair_id,
                'timeframe_type_id' => (int) $row->timeframe_type_id,
                'price_date' => $row->candle_at,
                'intrabar_phase' => $row->intrabar_phase,
                'open' => (float) $row->open,
                'high' => (float) $row->high,
                'low' => (float) $row->low,
                'close' => (float) $row->close,
                'mid_low' => (float) $row->mid_low,
                'midpoint' => (float) $row->midpoint,
                'mid_high' => (float) $row->mid_high,
                'source_high' => (float) $row->source_high,
                'source_low' => (float) $row->source_low,
                'bid_open' => $this->optionalFloat($row->bid_open),
                'bid_high' => $this->optionalFloat($row->bid_high),
                'bid_low' => $this->optionalFloat($row->bid_low),
                'bid_close' => $this->optionalFloat($row->bid_close),
                'bid_mid_low' => $this->optionalFloat($row->bid_mid_low),
                'bid_midpoint' => $this->optionalFloat($row->bid_midpoint),
                'bid_mid_high' => $this->optionalFloat($row->bid_mid_high),
                'ask_open' => $this->optionalFloat($row->ask_open),
                'ask_high' => $this->optionalFloat($row->ask_high),
                'ask_low' => $this->optionalFloat($row->ask_low),
                'ask_close' => $this->optionalFloat($row->ask_close),
                'ask_mid_low' => $this->optionalFloat($row->ask_mid_low),
                'ask_midpoint' => $this->optionalFloat($row->ask_midpoint),
                'ask_mid_high' => $this->optionalFloat($row->ask_mid_high),
                'volume' => $this->optionalFloat($row->volume),
                'volume_type' => $row->volume_type,
            ],
            'result' => (bool) $row->result,
            'signal' => $row->signal,
            'quantity' => $this->optionalFloat($row->quantity),
            'quantity_unit' => $row->quantity_unit,
            'stop_loss' => $this->optionalFloat($row->stop_loss),
            'take_profit' => $this->optionalFloat($row->take_profit),
            'entry_order_status' => $row->entry_order_status,
            'entry_limit_price' => $this->optionalFloat($row->entry_limit_price),
            'entry_rejection_reason' => $row->entry_rejection_reason,
        ];
    }

    private function optionalFloat(mixed $value): ?float
    {
        return $value === null ? null : (float) $value;
    }
}
