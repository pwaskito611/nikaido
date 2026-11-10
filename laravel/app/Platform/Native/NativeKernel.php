<?php

declare(strict_types=1);

namespace App\Platform\Native;

use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\Backtest\Config\TradeCostComponentConfig;
use App\Feature\Backtest\Data\MarketTypeBacktests\PortfolioCapitalEvent;
use App\Feature\Evaluation\Data\MonteCarloTrade;
use App\Feature\MarketPairs\Data\InvalidCfdContractSpecification;
use App\Feature\MarketPairs\Data\MarketPairMarketData;
use App\Feature\MarketPairs\Data\NoMarketPriceData;
use App\Feature\MarketPrice\Model\MarketPrice;
use Exact\Collection\Vec;
use FFI;
use FFI\CData;
use FFI\Exception as FfiException;
use Illuminate\Container\Container;
use InvalidArgumentException;
use Nikaido\Strategy\Enums\IntrabarPhase;
use Nikaido\Strategy\Enums\StrategySignal;
use Nikaido\Strategy\Models\CashFlowDataCollection;
use Nikaido\Strategy\Models\StrategyDecision;
use Nikaido\Strategy\Models\StrategyExecutionContext;
use Nikaido\Strategy\Models\StrategyMarketEvent;
use RuntimeException;
use UnexpectedValueException;

final class NativeKernel
{
    private const ABI_VERSION = 33;

    private const BACKTEST_CANDLE_BATCH_SIZE = 2048;

    private ?FFI $ffi = null;

    public function assertAvailable(): void
    {
        $this->ffi();
    }

    public function newStrategyState(): CData
    {
        $ffi = $this->ffi();
        $state = $ffi->new('NkbStrategyState');
        $ffi->nkb_strategy_state_init(FFI::addr($state));

        return $state;
    }

    /**
     * @param  array<string, mixed>  $state
     */
    public function loadStrategyState(CData $nativeState, array $state): bool
    {
        $completedFast = $this->optionalFiniteNumber($state['completedFast'] ?? null, 'completedFast');
        $completedSlow = $this->optionalFiniteNumber($state['completedSlow'] ?? null, 'completedSlow');
        $completedCloses = $state['completedCloses'] ?? [];
        if (! is_array($completedCloses) || ! array_is_list($completedCloses) || count($completedCloses) > 200) {
            throw new InvalidArgumentException('Completed strategy closes must be a list of at most 200 values.');
        }
        foreach ($completedCloses as $close) {
            if (! is_numeric($close) || ! is_finite((float) $close)) {
                throw new InvalidArgumentException('Completed strategy closes must be finite numbers.');
            }
        }
        $historyInitialized = $state['historyInitialized'] ?? false;
        if (! is_bool($historyInitialized)) {
            throw new InvalidArgumentException('Strategy history state must be a boolean.');
        }
        $pendingSignal = match ($state['pendingSignal'] ?? StrategySignal::None->value) {
            StrategySignal::None->value => 0,
            StrategySignal::Long->value => 1,
            StrategySignal::Short->value => 2,
            default => throw new InvalidArgumentException('Pending strategy signal state is invalid.'),
        };
        $openTimestamp = $state['openCandleTimestamp'] ?? '';
        $lastCloseTimestamp = $state['lastProcessedCloseTimestamp'] ?? '';
        if (! is_string($openTimestamp) || ! is_string($lastCloseTimestamp)) {
            throw new InvalidArgumentException('Strategy timestamps must be strings.');
        }

        $ffi = $this->ffi();
        $closeCount = count($completedCloses);
        $closes = $closeCount > 0 ? $ffi->new("double[{$closeCount}]") : null;
        foreach ($completedCloses as $index => $close) {
            $closes[$index] = (float) $close;
        }
        $status = $ffi->nkb_strategy_state_load(
            FFI::addr($nativeState),
            $completedFast === null ? 0 : 1,
            $completedFast ?? 0.0,
            $completedSlow === null ? 0 : 1,
            $completedSlow ?? 0.0,
            $closes === null ? null : FFI::addr($closes[0]),
            $closeCount,
            $historyInitialized ? 1 : 0,
            $pendingSignal,
            $openTimestamp,
            $lastCloseTimestamp,
        );
        $this->assertSuccess($status, 'native strategy state restoration');

        return $historyInitialized;
    }

    /**
     * @return array{decision: StrategyDecision, initialized: bool}
     */
    public function strategyStep(
        CData $state,
        StrategyMarketEvent $event,
        StrategyExecutionContext $context,
        bool $initializeHistory,
    ): array {
        $ffi = $this->ffi();
        $previousCandles = $event->previousCandles;
        $previousCount = $initializeHistory ? $previousCandles->count() : 0;
        $previousCloses = $previousCount > 0
            ? $ffi->new("double[{$previousCount}]")
            : null;
        if ($previousCloses !== null) {
            foreach ($previousCandles as $index => $candle) {
                $previousCloses[$index] = $this->number($candle->close ?? null);
            }
        }

        $lastPrevious = $previousCandles->isEmpty()
            ? null
            : $previousCandles->at($previousCandles->count() - 1);
        $output = $ffi->new('NkbStrategyDecision');
        $current = $event->currentBar;
        $phase = match ($current->phase) {
            IntrabarPhase::Open => 0,
            IntrabarPhase::Low => 1,
            IntrabarPhase::MidLow => 2,
            IntrabarPhase::Midpoint => 3,
            IntrabarPhase::MidHigh => 4,
            IntrabarPhase::High => 5,
            IntrabarPhase::Close => 6,
        };
        $timestamp = $current->timestamp->format('Y-m-d H:i:s.u');
        $status = $ffi->nkb_strategy_step(
            FFI::addr($state),
            $phase,
            $timestamp,
            $current->currentPrice,
            $current->bid ?? NAN,
            $current->ask ?? NAN,
            $lastPrevious === null ? 0 : 1,
            $this->number($lastPrevious?->low),
            $this->number($lastPrevious?->high),
            $this->number($lastPrevious?->bid_low),
            $this->number($lastPrevious?->ask_high),
            $previousCloses === null ? null : FFI::addr($previousCloses[0]),
            $previousCount,
            $context->currentCapital,
            $context->pnlPerPriceUnit,
            FFI::addr($output),
        );
        $this->assertSuccess($status, 'native strategy evaluation');

        return [
            'decision' => $this->strategyDecision($output),
            'initialized' => (bool) $state->history_initialized,
        ];
    }

    /** @return array<string, mixed> */
    public function strategyState(CData $state): array
    {
        $closes = [];
        for ($index = 0; $index < $state->completed_close_count; $index++) {
            $closes[] = (float) ((int) $state->completed_closes[$index] / 100_000_000);
        }

        return [
            'completedFast' => $state->has_completed_fast
                ? (float) ((int) $state->completed_fast / 100_000_000)
                : null,
            'completedSlow' => $state->has_completed_slow
                ? (float) ((int) $state->completed_slow / 100_000_000)
                : null,
            'completedCloses' => $closes,
            'historyInitialized' => (bool) $state->history_initialized,
            'pendingSignal' => match ((int) $state->pending_signal) {
                1 => StrategySignal::Long->value,
                2 => StrategySignal::Short->value,
                default => StrategySignal::None->value,
            },
            'openCandleTimestamp' => FFI::string($state->open_candle_timestamp) ?: null,
            'lastProcessedCloseTimestamp' => FFI::string($state->last_processed_close_timestamp) ?: null,
        ];
    }

    /**
     * @param  Vec<MarketPrice>  $candles
     * @return array{
     *     decisions: list<array<string, int|float|string|null>>,
     *     orders: list<array<string, int|float|string|null|array<int, float>>>,
     *     fills: list<array<string, int|float|string|null|array<int, float>>>,
     *     cashFlows: list<array<string, int|float>>,
     *     summary: array<string, int|float>
     * }
     */
    public function runBacktest(
        Vec $candles,
        SpecificPairTestConfig $config,
        MarketPairMarketData $marketData,
        CashFlowDataCollection $cashFlows,
    ): array {
        $candleCount = $candles->count();
        if ($candleCount === 0) {
            throw new InvalidArgumentException('A native backtest requires at least one candle.');
        }

        $contract = $marketData->contractSpecification
            ?? throw new InvalidArgumentException('A complete CFD contract profile is required for native backtests.');
        $quantityMultiplier = $marketData->quantityUnit->value === 'units'
            ? 1.0
            : (float) $marketData->contractSize;
        $window = $config->activeSchedule->nativeWindowMinutes();
        $ffi = $this->ffi();
        $input = $ffi->new("NkbBacktestInputCandle[{$candleCount}]");
        foreach ($candles as $index => $candle) {
            $this->writeCandle($input[$index]->candle, $candle);
            $timestamp = $candle->price_date->format('Y-m-d H:i:s.u');
            if (strlen($timestamp) >= 32) {
                throw new InvalidArgumentException('Backtest candle timestamps must fit the native ABI.');
            }
            FFI::memcpy($input[$index]->timestamp, $timestamp."\0", strlen($timestamp) + 1);
            $input[$index]->timestamp_micros = $this->timestampMicros($candle->price_date);
            $input[$index]->id = (int) $candle->id;
        }

        $nativeConfig = $ffi->new('NkbBacktestRuntimeConfig');
        $nativeConfig->from_timestamp_micros = $this->timestampMicros($config->from);
        $nativeConfig->to_timestamp_micros = $this->timestampMicros($config->to);
        $nativeConfig->active_from_minute = $window['from'];
        $nativeConfig->active_until_minute = $window['until'];
        $nativeConfig->excluded_weekdays_mask = array_reduce(
            $config->excludedDays->toArray(),
            static fn (int $mask, int $day): int => $mask | (1 << ($day - 1)),
            0,
        );
        $nativeConfig->initial_capital = $config->initialCapital;
        $nativeConfig->quantity_step = $contract->quantityStep;
        $nativeConfig->minimum_quantity = $contract->minimumQuantity;
        $nativeConfig->quantity_multiplier = $quantityMultiplier;
        $nativeConfig->pnl_per_price_unit = $contract->pnlPerPriceUnit();
        $nativeConfig->initial_margin_rate = $contract->initialMarginRate;
        $nativeConfig->partial_fill_enabled = $config->partialFill->enabled ? 1 : 0;
        $nativeConfig->partial_fill_mode = $config->partialFill->mode->value === 'volume' ? 1 : 0;
        $nativeConfig->unfilled_order_policy = $config->partialFill->unfilledOrderPolicy->value === 'cancel' ? 1 : 0;
        $nativeConfig->partial_fill_ratio = $config->partialFill->ratio;
        $nativeConfig->max_participation_rate = $config->partialFill->maxParticipationRate;
        $nativeConfig->slippage_enabled = $config->slippage->enabled ? 1 : 0;
        $nativeConfig->slippage_mode = match ($config->slippage->mode->value) {
            'fixed' => 0,
            'dynamic' => 1,
            'random' => 2,
        };
        $nativeConfig->slippage_direction = $config->slippage->direction->value === 'random' ? 1 : 0;
        $nativeConfig->slippage_distribution = $config->slippage->distribution->value === 'normal' ? 1 : 0;
        $nativeConfig->pip_size = $config->slippage->pipSize
            ?? (strtoupper($config->quote) === 'JPY' ? 0.01 : 0.0001);
        $nativeConfig->fixed_slippage = $config->slippage->fixedSlippage;
        $nativeConfig->minimum_slippage = $config->slippage->minimumSlippage;
        $nativeConfig->maximum_slippage = $config->slippage->maximumSlippage;
        $nativeConfig->slippage_mean = $config->slippage->mean;
        $nativeConfig->slippage_standard_deviation = $config->slippage->standardDeviation;
        $nativeConfig->base_slippage = $config->slippage->baseSlippage;
        $nativeConfig->volatility_factor = $config->slippage->volatilityFactor;
        $nativeConfig->volume_impact_factor = $config->slippage->volumeImpactFactor;
        $nativeConfig->spread_factor = $config->slippage->spreadFactor;
        $nativeConfig->random_seed = $config->slippage->randomSeed ?? random_int(1, 2_147_483_647);
        $nativeConfig->trade_costs_enabled = $config->tradeCosts->enabled ? 1 : 0;
        $nativeConfig->cash_flows_enabled = $config->includeCashFlows ? 1 : 0;

        $costNames = [
            'commission', 'exchange_fee', 'clearing_fee', 'regulatory_fee',
            'transaction_tax', 'borrow_fee', 'financing_fee',
        ];
        $costMethodCodes = [
            'per_order' => 0,
            'transaction_value_percent' => 1,
            'per_quantity' => 2,
            'daily_notional_percent' => 3,
        ];
        $costSideCodes = ['both' => 0, 'entry' => 1, 'exit' => 2];
        foreach ($config->tradeCosts->components() as $name => $component) {
            $index = array_search($name, $costNames, true);
            $nativeConfig->trade_cost_rates[$index] = $component->rate;
            $nativeConfig->trade_cost_methods[$index] = $costMethodCodes[$component->method];
            $nativeConfig->trade_cost_component_enabled[$index] = $component->enabled ? 1 : 0;
            $nativeConfig->trade_cost_applies_to[$index] = $costSideCodes[$component->appliesTo];
        }

        $cashFlowEvents = $cashFlows->availableAt($config->to);
        $cashFlowCount = count($cashFlowEvents);
        $nativeCashFlows = $cashFlowCount > 0
            ? $ffi->new("NkbBacktestCashFlow[{$cashFlowCount}]")
            : null;
        foreach ($cashFlowEvents as $index => $cashFlow) {
            $nativeCashFlows[$index]->id = $cashFlow->id;
            $nativeCashFlows[$index]->event_type = $cashFlow->eventType === 'dividend_adjustment' ? 1 : 0;
            $nativeCashFlows[$index]->status = match ($cashFlow->status) {
                'confirmed' => 1,
                'paid' => 2,
                default => 0,
            };
            $nativeCashFlows[$index]->has_ex_date = $cashFlow->exDate === null ? 0 : 1;
            $nativeCashFlows[$index]->ex_date_timestamp_micros = $cashFlow->exDate === null
                ? 0
                : $this->timestampMicros($cashFlow->exDate);
            $nativeCashFlows[$index]->available_timestamp_micros = $this->timestampMicros($cashFlow->availableAt);
            $nativeCashFlows[$index]->amount_per_unit = $cashFlow->amountPerUnit;
        }

        $eventCapacity = $candleCount * count(IntrabarPhase::cases());
        $fillCapacity = $config->partialFill->enabled ? $eventCapacity * 2 : $candleCount * 2;
        $decisions = $ffi->new("NkbBacktestRuntimeDecision[{$eventCapacity}]");
        $orders = $ffi->new("NkbBacktestRuntimeOrder[{$candleCount}]");
        $fills = $ffi->new("NkbBacktestRuntimeFill[{$fillCapacity}]");
        $runtimeCashFlows = $cashFlowCount > 0
            ? $ffi->new("NkbBacktestRuntimeCashFlow[{$cashFlowCount}]")
            : null;
        $summary = $ffi->new('NkbBacktestRuntimeResult');
        $runInput = $ffi->new('NkbApiBacktestRunInput');
        $runInput->candles = FFI::addr($input[0]);
        $runInput->candle_count = $candleCount;
        $runInput->config = FFI::addr($nativeConfig);
        $runInput->cash_flows = $nativeCashFlows === null ? null : FFI::addr($nativeCashFlows[0]);
        $runInput->cash_flow_count = $cashFlowCount;
        $runOutput = $ffi->new('NkbApiBacktestRunOutput');
        $runOutput->decisions = FFI::addr($decisions[0]);
        $runOutput->decision_capacity = $eventCapacity;
        $runOutput->orders = FFI::addr($orders[0]);
        $runOutput->order_capacity = $candleCount;
        $runOutput->fills = FFI::addr($fills[0]);
        $runOutput->fill_capacity = $fillCapacity;
        $runOutput->cash_flow_events = $runtimeCashFlows === null ? null : FFI::addr($runtimeCashFlows[0]);
        $runOutput->cash_flow_event_capacity = $cashFlowCount;
        $runOutput->result = FFI::addr($summary);
        $request = $ffi->new('NkbApiRequest');
        $request->version = $ffi->NKB_API_VERSION;
        $request->module = $ffi->NKB_API_MODULE_BACKTEST;
        $request->operation = $ffi->NKB_API_OPERATION_RUN;
        $request->input = $ffi->cast('const void *', FFI::addr($runInput));
        $request->input_size = FFI::sizeof($runInput);
        $response = $ffi->new('NkbApiResponse');
        $response->output = $ffi->cast('void *', FFI::addr($runOutput));
        $response->output_capacity = FFI::sizeof($runOutput);
        $status = $ffi->nikaido_execute(FFI::addr($request), FFI::addr($response));
        $this->assertSuccess($status, 'one-shot native backtest execution');

        $decisionRows = [];
        for ($index = 0; $index < $summary->processed_event_count; $index++) {
            $row = $decisions[$index];
            $decisionRows[] = [
                'timestamp' => FFI::string($row->timestamp),
                'phase' => (int) $row->phase,
                'is_active' => (int) $row->is_active,
                'signal' => (int) $row->signal,
                'has_stop_loss' => (int) $row->has_stop_loss,
                'stop_loss' => (float) $row->stop_loss,
                'has_take_profit' => (int) $row->has_take_profit,
                'take_profit' => (float) $row->take_profit,
                'has_quantity' => (int) $row->has_quantity,
                'quantity' => (float) $row->quantity,
                'entry_status' => (int) $row->entry_status,
                'rejection_reason' => (int) $row->rejection_reason,
                'mid' => $this->nullableNativeNumber((float) $row->mid),
                'source_high' => $this->nullableNativeNumber((float) $row->source_high),
                'source_low' => $this->nullableNativeNumber((float) $row->source_low),
                'bid' => $this->nullableNativeNumber((float) $row->bid),
                'ask' => $this->nullableNativeNumber((float) $row->ask),
                'volume' => $this->nullableNativeNumber((float) $row->volume),
                'volume_type' => (int) $row->volume_type,
                'observation_order_id' => (int) $row->observation_order_id,
                'has_observed_price' => (int) $row->has_observed_price,
                'observed_price' => (float) $row->observed_price,
                'observed_price_source' => (int) $row->observed_price_source,
                'update_adverse' => (int) $row->update_adverse,
                'adverse_price' => (float) $row->adverse_price,
                'adverse_source' => (int) $row->adverse_source,
                'update_favorable' => (int) $row->update_favorable,
                'favorable_price' => (float) $row->favorable_price,
                'favorable_source' => (int) $row->favorable_source,
                'update_stop_loss_distance' => (int) $row->update_stop_loss_distance,
                'stop_loss_distance' => (float) $row->stop_loss_distance,
                'update_take_profit_distance' => (int) $row->update_take_profit_distance,
                'take_profit_distance' => (float) $row->take_profit_distance,
            ];
        }

        $orderRows = [];
        for ($index = 0; $index < $summary->order_count; $index++) {
            $row = $orders[$index];
            $orderRows[] = [
                'id' => (int) $row->id,
                'signal' => (int) $row->signal,
                'is_closed' => (int) $row->is_closed,
                'open_timestamp' => FFI::string($row->open_timestamp),
                'close_timestamp' => FFI::string($row->close_timestamp),
                'entry_price' => (float) $row->entry_price,
                'close_price' => (float) $row->close_price,
                'stop_loss' => (float) $row->stop_loss,
                'take_profit' => (float) $row->take_profit,
                'strategy_quantity' => (float) $row->strategy_quantity,
                'quantity_multiplier' => (float) $row->quantity_multiplier,
                'pnl_multiplier' => (float) $row->pnl_multiplier,
                'requested_position_size' => (float) $row->requested_position_size,
                'position_size' => (float) $row->position_size,
                'remaining_entry_quantity' => (float) $row->remaining_entry_quantity,
                'remaining_position_size' => (float) $row->remaining_position_size,
                'closed_position_size' => (float) $row->closed_position_size,
                'cancelled_entry_quantity' => (float) $row->cancelled_entry_quantity,
                'cancelled_exit_quantity' => (float) $row->cancelled_exit_quantity,
                'requested_risk_amount' => (float) $row->requested_risk_amount,
                'risk_amount' => (float) $row->risk_amount,
                'requested_initial_margin' => (float) $row->requested_initial_margin,
                'capital_at_open' => (float) $row->capital_at_open,
                'capital_after_close' => (float) $row->capital_after_close,
                'gross_realized_profit_loss' => (float) $row->gross_realized_profit_loss,
                'realized_profit_loss' => (float) $row->realized_profit_loss,
                'profit_loss' => (float) $row->profit_loss,
                'close_reason' => (int) $row->close_reason,
                'entry_price_source' => (int) $row->entry_price_source,
                'pending_exit_reason' => (int) $row->pending_exit_reason,
                'pending_exit_quantity' => (float) $row->pending_exit_quantity,
                'first_fill_index' => (int) $row->first_fill_index,
                'fill_count' => (int) $row->fill_count,
                'trade_cost_totals' => $this->nativeDoubleArray($row->trade_cost_totals, count($costNames)),
                'entry_decision_index' => (int) $row->entry_decision_index,
            ];
        }
        $fillRows = [];
        for ($index = 0; $index < $summary->fill_count; $index++) {
            $row = $fills[$index];
            $fillRows[] = [
                'order_id' => (int) $row->order_id,
                'kind' => (int) $row->kind,
                'price_source' => (int) $row->price_source,
                'phase' => (int) $row->phase,
                'reason' => (int) $row->reason,
                'timestamp' => FFI::string($row->timestamp),
                'quantity' => (float) $row->quantity,
                'requested_quantity' => (float) $row->requested_quantity,
                'remaining_quantity' => (float) $row->remaining_quantity,
                'fill_ratio' => (float) $row->fill_ratio,
                'status' => (int) $row->status,
                'price' => (float) $row->price,
                'gross_profit_loss' => (float) $row->gross_profit_loss,
                'net_profit_loss' => (float) $row->net_profit_loss,
                'capital_after' => (float) $row->capital_after,
                'trade_costs' => $this->nativeDoubleArray($row->trade_costs, count($costNames)),
            ];
        }
        $cashFlowRows = [];
        for ($index = 0; $index < $summary->cash_flow_count; $index++) {
            $row = $runtimeCashFlows[$index];
            $cashFlowRows[] = [
                'event_id' => (int) $row->event_id,
                'event_type' => (int) $row->event_type,
                'status' => (int) $row->status,
                'ex_date_timestamp_micros' => (int) $row->ex_date_timestamp_micros,
                'available_timestamp_micros' => (int) $row->available_timestamp_micros,
                'order_id' => (int) $row->order_id,
                'timestamp_micros' => (int) $row->timestamp_micros,
                'quantity' => (float) $row->quantity,
                'amount_per_unit' => (float) $row->amount_per_unit,
                'amount' => (float) $row->amount,
            ];
        }

        return [
            'decisions' => $decisionRows,
            'orders' => $orderRows,
            'fills' => $fillRows,
            'cashFlows' => $cashFlowRows,
            'summary' => [
                'initial_capital' => (float) $summary->initial_capital,
                'ending_capital' => (float) $summary->ending_capital,
                'gross_realized_profit_loss' => (float) $summary->gross_realized_profit_loss,
                'realized_profit_loss' => (float) $summary->realized_profit_loss,
                'total_trade_costs' => (float) $summary->total_trade_costs,
                'total_cash_flows' => (float) $summary->total_cash_flows,
                'processed_event_count' => (int) $summary->processed_event_count,
            ],
        ];
    }

    /**
     * @param  Vec<MarketPrice>  $candles
     */
    /**
     * Load database data and execute the complete backtest in one Native call.
     *
     * @return array{
     *     result: array<string, mixed>,
     *     candles: list<array<string, int|float|string|null>>,
     *     contract: array<string, int|float>,
     *     quantity_unit: string,
     *     contract_size: float
     * }
     */
    public function runDatabaseBacktest(
        SpecificPairTestConfig $config,
        int $marketPairId,
    ): array {
        if ($marketPairId < 1 || $config->timeframeTypeId === null) {
            throw new InvalidArgumentException('Database-backed backtests require pair and timeframe IDs.');
        }

        $ffi = $this->ffi();
        $nativeConfig = $ffi->new('NkbBacktestRuntimeConfig');
        $window = $config->activeSchedule->nativeWindowMinutes();
        $nativeConfig->from_timestamp_micros = $this->timestampMicros($config->from);
        $nativeConfig->to_timestamp_micros = $this->timestampMicros($config->to);
        $nativeConfig->active_from_minute = $window['from'];
        $nativeConfig->active_until_minute = $window['until'];
        $nativeConfig->excluded_weekdays_mask = array_reduce(
            $config->excludedDays->toArray(),
            static fn (int $mask, int $day): int => $mask | (1 << ($day - 1)),
            0,
        );
        $nativeConfig->initial_capital = $config->initialCapital;
        $nativeConfig->partial_fill_enabled = $config->partialFill->enabled ? 1 : 0;
        $nativeConfig->partial_fill_mode = $config->partialFill->mode->value === 'volume' ? 1 : 0;
        $nativeConfig->unfilled_order_policy = $config->partialFill->unfilledOrderPolicy->value === 'cancel' ? 1 : 0;
        $nativeConfig->partial_fill_ratio = $config->partialFill->ratio;
        $nativeConfig->max_participation_rate = $config->partialFill->maxParticipationRate;
        $nativeConfig->slippage_enabled = $config->slippage->enabled ? 1 : 0;
        $nativeConfig->slippage_mode = match ($config->slippage->mode->value) {
            'fixed' => 0,
            'dynamic' => 1,
            'random' => 2,
        };
        $nativeConfig->slippage_direction = $config->slippage->direction->value === 'random' ? 1 : 0;
        $nativeConfig->slippage_distribution = $config->slippage->distribution->value === 'normal' ? 1 : 0;
        $nativeConfig->pip_size = $config->slippage->pipSize
            ?? (strtoupper($config->quote) === 'JPY' ? 0.01 : 0.0001);
        $nativeConfig->fixed_slippage = $config->slippage->fixedSlippage;
        $nativeConfig->minimum_slippage = $config->slippage->minimumSlippage;
        $nativeConfig->maximum_slippage = $config->slippage->maximumSlippage;
        $nativeConfig->slippage_mean = $config->slippage->mean;
        $nativeConfig->slippage_standard_deviation = $config->slippage->standardDeviation;
        $nativeConfig->base_slippage = $config->slippage->baseSlippage;
        $nativeConfig->volatility_factor = $config->slippage->volatilityFactor;
        $nativeConfig->volume_impact_factor = $config->slippage->volumeImpactFactor;
        $nativeConfig->spread_factor = $config->slippage->spreadFactor;
        $nativeConfig->random_seed = $config->slippage->randomSeed ?? random_int(1, 2_147_483_647);
        $nativeConfig->trade_costs_enabled = $config->tradeCosts->enabled ? 1 : 0;
        $nativeConfig->cash_flows_enabled = $config->includeCashFlows ? 1 : 0;

        $costNames = [
            'commission', 'exchange_fee', 'clearing_fee', 'regulatory_fee',
            'transaction_tax', 'borrow_fee', 'financing_fee',
        ];
        $costMethodCodes = [
            'per_order' => 0,
            'transaction_value_percent' => 1,
            'per_quantity' => 2,
            'daily_notional_percent' => 3,
        ];
        $costSideCodes = ['both' => 0, 'entry' => 1, 'exit' => 2];
        foreach ($config->tradeCosts->components() as $name => $component) {
            $index = array_search($name, $costNames, true);
            $nativeConfig->trade_cost_rates[$index] = $component->rate;
            $nativeConfig->trade_cost_methods[$index] = $costMethodCodes[$component->method];
            $nativeConfig->trade_cost_component_enabled[$index] = $component->enabled ? 1 : 0;
            $nativeConfig->trade_cost_applies_to[$index] = $costSideCodes[$component->appliesTo];
        }

        $connectionName = $this->setting('database.default');
        $connection = $this->setting('database.connections.'.$connectionName, []);
        if (($connection['driver'] ?? null) !== 'mysql') {
            throw new RuntimeException('Native database backtests currently require the MySQL connection driver.');
        }
        foreach (['host', 'database', 'username', 'password', 'port'] as $required) {
            if (! array_key_exists($required, $connection)) {
                throw new RuntimeException("Resolved database connection is missing {$required}.");
            }
        }

        $input = $ffi->new('NkbApiDatabaseBacktestRunInput');
        $nativeStrings = [];
        foreach ([
            'host' => (string) $connection['host'],
            'username' => (string) $connection['username'],
            'password' => (string) $connection['password'],
            'database' => (string) $connection['database'],
            'from' => $config->from->format('Y-m-d H:i:s.u'),
            'to' => $config->to->format('Y-m-d H:i:s.u'),
        ] as $field => $value) {
            $nativeStrings[$field] = $ffi->new('char['.(strlen($value) + 1).']');
            FFI::memcpy($nativeStrings[$field], $value."\0", strlen($value) + 1);
            $input->{$field} = FFI::addr($nativeStrings[$field][0]);
        }
        $input->port = (int) $connection['port'];
        $input->market_pair_id = $marketPairId;
        $input->timeframe_type_id = $config->timeframeTypeId;
        $input->config = $nativeConfig;

        $output = $ffi->new('NkbApiDatabaseBacktestRunOutput');
        $request = $ffi->new('NkbApiRequest');
        $request->version = $ffi->NKB_API_VERSION;
        $request->module = $ffi->NKB_API_MODULE_BACKTEST;
        $request->operation = $ffi->NKB_API_OPERATION_RUN_DATABASE_BACKTEST;
        $request->input = $ffi->cast('const void *', FFI::addr($input));
        $request->input_size = FFI::sizeof($input);
        $response = $ffi->new('NkbApiResponse');
        $response->output = $ffi->cast('void *', FFI::addr($output));
        $response->output_capacity = FFI::sizeof($output);

        $status = $ffi->nikaido_execute(FFI::addr($request), FFI::addr($response));
        if ($status === $ffi->NKB_STATUS_INVALID_CONTRACT_SPECIFICATION) {
            throw new InvalidCfdContractSpecification(
                'The selected pair has an incomplete or invalid CFD contract profile.',
            );
        }
        if ($status === $ffi->NKB_STATUS_NO_MARKET_DATA) {
            throw new NoMarketPriceData(
                'No market price candles were found for this pair, timeframe, and date range.',
            );
        }
        $this->assertSuccess($status, 'one-shot database backtest execution');

        try {
            return $this->readDatabaseBacktestOutput($ffi, $output, $costNames);
        } finally {
            foreach ([
                $output->candles,
                $output->decisions,
                $output->orders,
                $output->fills,
                $output->cash_flow_events,
            ] as $allocated) {
                if (! FFI::isNull($allocated)) {
                    FFI::free($allocated);
                }
            }
        }
    }

    /**
     * @param  list<string>  $costNames
     * @return array<string, mixed>
     */
    private function readDatabaseBacktestOutput(FFI $ffi, CData $output, array $costNames): array
    {
        $candles = [];
        for ($index = 0; $index < $output->candle_count; $index++) {
            $row = $output->candles[$index];
            $timestamp = FFI::string($row->timestamp);
            $candles[] = [
                'id' => (int) $row->id,
                'price_date' => $timestamp,
                'open' => $this->nullableNativeNumber((float) $row->candle->open),
                'high' => $this->nullableNativeNumber((float) $row->candle->high),
                'low' => $this->nullableNativeNumber((float) $row->candle->low),
                'close' => $this->nullableNativeNumber((float) $row->candle->close),
                'bid_open' => $this->nullableNativeNumber((float) $row->candle->bid_open),
                'bid_high' => $this->nullableNativeNumber((float) $row->candle->bid_high),
                'bid_low' => $this->nullableNativeNumber((float) $row->candle->bid_low),
                'bid_close' => $this->nullableNativeNumber((float) $row->candle->bid_close),
                'ask_open' => $this->nullableNativeNumber((float) $row->candle->ask_open),
                'ask_high' => $this->nullableNativeNumber((float) $row->candle->ask_high),
                'ask_low' => $this->nullableNativeNumber((float) $row->candle->ask_low),
                'ask_close' => $this->nullableNativeNumber((float) $row->candle->ask_close),
                'volume' => $this->nullableNativeNumber((float) $row->candle->volume),
                'volume_type' => match ((int) $row->candle->volume_type) {
                    1 => 'traded',
                    2 => 'tick',
                    0 => null,
                    default => 'unknown',
                },
            ];
        }

        $decisions = [];
        for ($index = 0; $index < $output->decision_count; $index++) {
            $row = $output->decisions[$index];
            $decisions[] = [
                'timestamp' => FFI::string($row->timestamp),
                'phase' => (int) $row->phase,
                'is_active' => (int) $row->is_active,
                'signal' => (int) $row->signal,
                'has_stop_loss' => (int) $row->has_stop_loss,
                'stop_loss' => (float) $row->stop_loss,
                'has_take_profit' => (int) $row->has_take_profit,
                'take_profit' => (float) $row->take_profit,
                'has_quantity' => (int) $row->has_quantity,
                'quantity' => (float) $row->quantity,
                'entry_status' => (int) $row->entry_status,
                'rejection_reason' => (int) $row->rejection_reason,
                'mid' => $this->nullableNativeNumber((float) $row->mid),
                'source_high' => $this->nullableNativeNumber((float) $row->source_high),
                'source_low' => $this->nullableNativeNumber((float) $row->source_low),
                'bid' => $this->nullableNativeNumber((float) $row->bid),
                'ask' => $this->nullableNativeNumber((float) $row->ask),
                'volume' => $this->nullableNativeNumber((float) $row->volume),
                'volume_type' => (int) $row->volume_type,
                'observation_order_id' => (int) $row->observation_order_id,
                'has_observed_price' => (int) $row->has_observed_price,
                'observed_price' => (float) $row->observed_price,
                'observed_price_source' => (int) $row->observed_price_source,
                'update_adverse' => (int) $row->update_adverse,
                'adverse_price' => (float) $row->adverse_price,
                'adverse_source' => (int) $row->adverse_source,
                'update_favorable' => (int) $row->update_favorable,
                'favorable_price' => (float) $row->favorable_price,
                'favorable_source' => (int) $row->favorable_source,
                'update_stop_loss_distance' => (int) $row->update_stop_loss_distance,
                'stop_loss_distance' => (float) $row->stop_loss_distance,
                'update_take_profit_distance' => (int) $row->update_take_profit_distance,
                'take_profit_distance' => (float) $row->take_profit_distance,
            ];
        }
        $orders = [];
        for ($index = 0; $index < $output->order_count; $index++) {
            $row = $output->orders[$index];
            $orders[] = [
                'id' => (int) $row->id,
                'signal' => (int) $row->signal,
                'is_closed' => (int) $row->is_closed,
                'open_timestamp' => FFI::string($row->open_timestamp),
                'close_timestamp' => FFI::string($row->close_timestamp),
                'entry_price' => (float) $row->entry_price,
                'close_price' => (float) $row->close_price,
                'stop_loss' => (float) $row->stop_loss,
                'take_profit' => (float) $row->take_profit,
                'strategy_quantity' => (float) $row->strategy_quantity,
                'quantity_multiplier' => (float) $row->quantity_multiplier,
                'pnl_multiplier' => (float) $row->pnl_multiplier,
                'requested_position_size' => (float) $row->requested_position_size,
                'position_size' => (float) $row->position_size,
                'remaining_entry_quantity' => (float) $row->remaining_entry_quantity,
                'remaining_position_size' => (float) $row->remaining_position_size,
                'closed_position_size' => (float) $row->closed_position_size,
                'cancelled_entry_quantity' => (float) $row->cancelled_entry_quantity,
                'cancelled_exit_quantity' => (float) $row->cancelled_exit_quantity,
                'requested_risk_amount' => (float) $row->requested_risk_amount,
                'risk_amount' => (float) $row->risk_amount,
                'requested_initial_margin' => (float) $row->requested_initial_margin,
                'capital_at_open' => (float) $row->capital_at_open,
                'capital_after_close' => (float) $row->capital_after_close,
                'gross_realized_profit_loss' => (float) $row->gross_realized_profit_loss,
                'realized_profit_loss' => (float) $row->realized_profit_loss,
                'profit_loss' => (float) $row->profit_loss,
                'close_reason' => (int) $row->close_reason,
                'entry_price_source' => (int) $row->entry_price_source,
                'pending_exit_reason' => (int) $row->pending_exit_reason,
                'pending_exit_quantity' => (float) $row->pending_exit_quantity,
                'first_fill_index' => (int) $row->first_fill_index,
                'fill_count' => (int) $row->fill_count,
                'trade_cost_totals' => $this->nativeDoubleArray($row->trade_cost_totals, count($costNames)),
                'entry_decision_index' => (int) $row->entry_decision_index,
            ];
        }
        $fills = [];
        for ($index = 0; $index < $output->fill_count; $index++) {
            $row = $output->fills[$index];
            $fills[] = [
                'order_id' => (int) $row->order_id,
                'kind' => (int) $row->kind,
                'price_source' => (int) $row->price_source,
                'phase' => (int) $row->phase,
                'reason' => (int) $row->reason,
                'timestamp' => FFI::string($row->timestamp),
                'quantity' => (float) $row->quantity,
                'requested_quantity' => (float) $row->requested_quantity,
                'remaining_quantity' => (float) $row->remaining_quantity,
                'fill_ratio' => (float) $row->fill_ratio,
                'status' => (int) $row->status,
                'price' => (float) $row->price,
                'gross_profit_loss' => (float) $row->gross_profit_loss,
                'net_profit_loss' => (float) $row->net_profit_loss,
                'capital_after' => (float) $row->capital_after,
                'trade_costs' => $this->nativeDoubleArray($row->trade_costs, count($costNames)),
            ];
        }
        $cashFlows = [];
        for ($index = 0; $index < $output->cash_flow_event_count; $index++) {
            $row = $output->cash_flow_events[$index];
            $cashFlows[] = [
                'event_id' => (int) $row->event_id,
                'event_type' => (int) $row->event_type,
                'status' => (int) $row->status,
                'ex_date_timestamp_micros' => (int) $row->ex_date_timestamp_micros,
                'available_timestamp_micros' => (int) $row->available_timestamp_micros,
                'order_id' => (int) $row->order_id,
                'timestamp_micros' => (int) $row->timestamp_micros,
                'quantity' => (float) $row->quantity,
                'amount_per_unit' => (float) $row->amount_per_unit,
                'amount' => (float) $row->amount,
            ];
        }

        return [
            'result' => [
                'decisions' => $decisions,
                'orders' => $orders,
                'fills' => $fills,
                'cashFlows' => $cashFlows,
                'summary' => [
                    'initial_capital' => (float) $output->result->initial_capital,
                    'ending_capital' => (float) $output->result->ending_capital,
                    'gross_realized_profit_loss' => (float) $output->result->gross_realized_profit_loss,
                    'realized_profit_loss' => (float) $output->result->realized_profit_loss,
                    'total_trade_costs' => (float) $output->result->total_trade_costs,
                    'total_cash_flows' => (float) $output->result->total_cash_flows,
                    'processed_event_count' => (int) $output->result->processed_event_count,
                ],
            ],
            'candles' => $candles,
            'contract' => [
                'contract_size' => (float) $output->contract_size,
                'tick_size' => (float) $output->tick_size,
                'tick_value' => (float) $output->tick_value,
                'minimum_quantity' => (float) $output->minimum_quantity,
                'quantity_step' => (float) $output->quantity_step,
                'initial_margin_rate' => (float) $output->initial_margin_rate,
                'pnl_currency' => 'USD',
            ],
            'quantity_unit' => match ((int) $output->quantity_unit) {
                0 => 'units',
                1 => 'contract',
                2 => 'lot',
                default => throw new UnexpectedValueException('Native returned an unsupported quantity unit.'),
            },
            'contract_size' => (float) $output->contract_size,
        ];
    }

    public function buildIntrabar(Vec $candles): ?CData
    {
        $count = $candles->count();
        if ($count === 0) {
            return null;
        }

        $ffi = $this->ffi();
        $input = $ffi->new("NkbCandle[{$count}]");
        foreach ($candles as $index => $candle) {
            foreach ([
                'open', 'high', 'low', 'close',
                'bid_open', 'bid_high', 'bid_low', 'bid_close',
                'ask_open', 'ask_high', 'ask_low', 'ask_close', 'volume',
            ] as $field) {
                $input[$index]->{$field} = $this->number($candle->{$field});
            }
            $input[$index]->volume_type = match ($candle->volume_type) {
                'traded' => 1,
                'tick' => 2,
                null => 0,
                default => 3,
            };
        }

        $outputCount = $count * 7;
        $output = $ffi->new("NkbIntrabarPoint[{$outputCount}]");
        $status = $ffi->nkb_build_intrabar(
            FFI::addr($input[0]),
            $count,
            FFI::addr($output[0]),
            $outputCount,
        );
        $this->assertSuccess($status, 'intrabar event generation');

        for ($index = 0; $index < $outputCount; $index++) {
            if ($output[$index]->phase < 0 || $output[$index]->phase > 6) {
                throw new UnexpectedValueException('Native intrabar output contains an unsupported phase.');
            }
        }

        return $output;
    }

    /**
     * @param  Vec<MarketPrice>  $candles
     * @return \Generator<int, StrategyDecision>
     */
    public function backtestStrategyDecisions(
        Vec $candles,
        float $currentCapital,
        float $pnlPerPriceUnit,
    ): \Generator {
        $candleCount = $candles->count();
        if ($candleCount === 0) {
            return;
        }

        $ffi = $this->ffi();
        $state = $ffi->new('NkbStrategyState');
        $ffi->nkb_strategy_state_init(FFI::addr($state));
        $previousCandle = null;

        for ($offset = 0; $offset < $candleCount; $offset += self::BACKTEST_CANDLE_BATCH_SIZE) {
            $batch = $candles->slice($offset, self::BACKTEST_CANDLE_BATCH_SIZE);
            $batchCount = $batch->count();
            $eventCount = $batchCount * count(IntrabarPhase::cases());
            $input = $ffi->new("NkbBacktestInputCandle[{$batchCount}]");
            $output = $ffi->new("NkbStrategyDecision[{$eventCount}]");

            foreach ($batch as $index => $candle) {
                foreach ([
                    'open', 'high', 'low', 'close',
                    'bid_open', 'bid_high', 'bid_low', 'bid_close',
                    'ask_open', 'ask_high', 'ask_low', 'ask_close', 'volume',
                ] as $field) {
                    $input[$index]->candle->{$field} = $this->number($candle->{$field});
                }
                $input[$index]->candle->volume_type = match ($candle->volume_type) {
                    'traded' => 1,
                    'tick' => 2,
                    null => 0,
                    default => 3,
                };
                $timestamp = $candle->price_date->format('Y-m-d H:i:s.u');
                if (strlen($timestamp) >= 32) {
                    throw new InvalidArgumentException('Backtest candle timestamps must fit the native ABI.');
                }
                FFI::memcpy($input[$index]->timestamp, $timestamp."\0", strlen($timestamp) + 1);
            }

            $previous = null;
            if ($previousCandle !== null) {
                $previous = $ffi->new('NkbCandle');
                foreach ([
                    'open', 'high', 'low', 'close',
                    'bid_open', 'bid_high', 'bid_low', 'bid_close',
                    'ask_open', 'ask_high', 'ask_low', 'ask_close', 'volume',
                ] as $field) {
                    $previous->{$field} = $this->number($previousCandle->{$field});
                }
                $previous->volume_type = match ($previousCandle->volume_type) {
                    'traded' => 1,
                    'tick' => 2,
                    null => 0,
                    default => 3,
                };
            }
            $status = $ffi->nkb_backtest_prepare_strategy(
                FFI::addr($state),
                $previous === null ? 0 : 1,
                $previous === null ? null : FFI::addr($previous),
                FFI::addr($input[0]),
                $batchCount,
                $currentCapital,
                $pnlPerPriceUnit,
                FFI::addr($output[0]),
                $eventCount,
            );
            $this->assertSuccess($status, 'batched native backtest strategy execution');

            for ($index = 0; $index < $eventCount; $index++) {
                yield $this->strategyDecision($output[$index]);
            }
            $previousCandle = $batch->at($batchCount - 1);
        }
    }

    /**
     * @param  Vec<MonteCarloTrade>  $trades
     * @return array{list<float>, list<float>, list<float>}
     */
    public function monteCarlo(
        Vec $trades,
        int $simulationCount,
        int $tradesPerSimulation,
        int $method,
        int $riskModel,
        float $initialCapital,
        int $randomSeed,
    ): array {
        $tradeCount = $trades->count();
        $ffi = $this->ffi();
        $profitLoss = $ffi->new("double[{$tradeCount}]");
        $capitalAtOpen = $ffi->new("double[{$tradeCount}]");
        foreach ($trades as $index => $trade) {
            $profitLoss[$index] = $trade->profitLoss;
            $capitalAtOpen[$index] = $trade->capitalAtOpen->getOrElse(NAN);
        }

        $results = $ffi->new("NkbMonteCarloResult[{$simulationCount}]");
        $monteCarloInput = $ffi->new('NkbApiMonteCarloInput');
        $monteCarloInput->profit_loss = FFI::addr($profitLoss[0]);
        $monteCarloInput->capital_at_open = FFI::addr($capitalAtOpen[0]);
        $monteCarloInput->trade_count = $tradeCount;
        $monteCarloInput->simulation_count = $simulationCount;
        $monteCarloInput->trades_per_simulation = $tradesPerSimulation;
        $monteCarloInput->method = $method;
        $monteCarloInput->risk_model = $riskModel;
        $monteCarloInput->initial_capital = $initialCapital;
        $monteCarloInput->random_seed = $randomSeed;
        $monteCarloOutput = $ffi->new('NkbApiMonteCarloOutput');
        $monteCarloOutput->results = FFI::addr($results[0]);
        $monteCarloOutput->result_capacity = $simulationCount;
        $request = $ffi->new('NkbApiRequest');
        $request->version = $ffi->NKB_API_VERSION;
        $request->module = $ffi->NKB_API_MODULE_EVALUATION;
        $request->operation = $ffi->NKB_API_OPERATION_RUN;
        $request->input = $ffi->cast('const void *', FFI::addr($monteCarloInput));
        $request->input_size = FFI::sizeof($monteCarloInput);
        $response = $ffi->new('NkbApiResponse');
        $response->output = $ffi->cast('void *', FFI::addr($monteCarloOutput));
        $response->output_capacity = FFI::sizeof($monteCarloOutput);
        $status = $ffi->nikaido_execute(FFI::addr($request), FFI::addr($response));
        $this->assertSuccess($status, 'Monte Carlo simulation');

        $equities = [];
        $drawdownsPercent = [];
        $drawdownsAmount = [];
        for ($index = 0; $index < $simulationCount; $index++) {
            $equities[] = (float) $results[$index]->final_equity;
            $drawdownsPercent[] = (float) $results[$index]->maximum_drawdown_percent;
            $drawdownsAmount[] = (float) $results[$index]->maximum_drawdown_amount;
        }

        return [$equities, $drawdownsPercent, $drawdownsAmount];
    }

    public function fillQuantity(
        float $requestedQuantity,
        float $remainingQuantity,
        float $capacity,
        float $fillRatio,
        bool $useCapacity,
    ): float {
        $ffi = $this->ffi();
        $output = $ffi->new('double[1]');
        $status = $ffi->nkb_fill_quantity(
            $requestedQuantity,
            $remainingQuantity,
            $capacity,
            $fillRatio,
            $useCapacity ? 1 : 0,
            FFI::addr($output[0]),
        );
        $this->assertSuccess($status, 'partial-fill calculation');

        return (float) $output[0];
    }

    public function backtestCandleCapacity(
        mixed $volume,
        ?string $volumeType,
        float $maxParticipationRate,
    ): float {
        $type = match ($volumeType) {
            null => 0,
            'traded' => 1,
            'tick' => 2,
            default => 3,
        };
        $ffi = $this->ffi();
        $output = $ffi->new('double[1]');
        $volumeValue = is_numeric($volume) && is_finite((float) $volume)
            ? (float) $volume
            : NAN;
        $status = $ffi->nkb_backtest_candle_capacity(
            $volume === null ? 0 : 1,
            $volumeValue,
            $type,
            $maxParticipationRate,
            FFI::addr($output[0]),
        );
        if ($status === 2) {
            throw new UnexpectedValueException(
                'Volume-based partial fills require finite, non-negative candle volume.',
            );
        }
        if ($status === 5) {
            if ($volumeType === 'tick') {
                throw new UnexpectedValueException(
                    'Tick volume is not traded quantity and cannot be used for volume-based partial fills.',
                );
            }
            throw new UnexpectedValueException("Unsupported candle volume type: {$volumeType}.");
        }
        if ($status === 3) {
            throw new UnexpectedValueException(
                'Volume-based partial fill capacity calculation overflowed.',
            );
        }
        $this->assertSuccess($status, 'volume-based partial-fill capacity calculation');

        return (float) $output[0];
    }

    public function backtestDynamicSlippagePips(
        float $filledQuantity,
        float $pipSize,
        float $baseSlippage,
        float $volatilityFactor,
        float $volumeImpactFactor,
        float $spreadFactor,
        float $maximumSlippage,
        bool $isEntry,
        MarketPrice $candle,
    ): float {
        $volumeType = match ($candle->volume_type) {
            null => 0,
            'traded' => 1,
            'tick' => 2,
            default => 3,
        };
        $ffi = $this->ffi();
        $input = $ffi->new('NkbDynamicSlippageInput');
        $input->filled_quantity = $filledQuantity;
        $input->pip_size = $pipSize;
        $input->base_slippage = $baseSlippage;
        $input->volatility_factor = $volatilityFactor;
        $input->volume_impact_factor = $volumeImpactFactor;
        $input->spread_factor = $spreadFactor;
        $input->maximum_slippage = $maximumSlippage;
        $input->source_high = $this->number($candle->source_high ?? $candle->high);
        $input->source_low = $this->number($candle->source_low ?? $candle->low);
        $input->volume = $this->number($candle->volume);
        $input->bid_open = $this->number($candle->bid_open);
        $input->ask_open = $this->number($candle->ask_open);
        $input->bid_close = $this->number($candle->bid_close);
        $input->ask_close = $this->number($candle->ask_close);
        $input->volume_type = $volumeType;
        $input->is_entry = $isEntry ? 1 : 0;
        $output = $ffi->new('double[1]');
        $status = $ffi->nkb_backtest_dynamic_slippage(
            FFI::addr($input),
            FFI::addr($output[0]),
        );
        if ($status === 5) {
            throw new UnexpectedValueException(
                'Dynamic slippage cannot use tick volume as traded liquidity.',
            );
        }
        if ($status === 6) {
            throw new UnexpectedValueException(
                'Dynamic slippage requires valid candle high and low values when the volatility factor is enabled.',
            );
        }
        if ($status === 7) {
            throw new UnexpectedValueException(
                'Dynamic slippage with a volume-impact factor requires positive, explicitly typed traded volume.',
            );
        }
        if ($status === 8) {
            $field = $isEntry ? 'open' : 'close';
            throw new UnexpectedValueException(
                "Dynamic slippage requires a valid bid/ask {$field} spread when the spread factor is enabled.",
            );
        }
        if ($status === 3) {
            throw new UnexpectedValueException('Dynamic slippage calculation overflowed.');
        }
        $this->assertSuccess($status, 'dynamic slippage calculation');

        return (float) $output[0];
    }

    public function backtestApplySlippage(
        float $referencePrice,
        float $slippagePips,
        float $pipSize,
        bool $isBuy,
    ): float {
        $ffi = $this->ffi();
        $input = $ffi->new('NkbBacktestSlippageInput');
        $input->reference_price = $referencePrice;
        $input->slippage_pips = $slippagePips;
        $input->pip_size = $pipSize;
        $input->is_buy = $isBuy ? 1 : 0;
        $output = $ffi->new('double[1]');
        $status = $ffi->nkb_backtest_apply_slippage(
            FFI::addr($input),
            FFI::addr($output[0]),
        );
        if ($status === 9) {
            throw new UnexpectedValueException(
                'Calculated slippage produced an invalid execution price.',
            );
        }
        $this->assertSuccess($status, 'slippage execution-price calculation');

        return (float) $output[0];
    }

    public function backtestSampleRandomSlippagePips(
        float $minimumSlippage,
        float $maximumSlippage,
        float $mean,
        float $standardDeviation,
        int $distribution,
        float $uniformFirst,
        float $uniformSecond,
    ): float {
        $ffi = $this->ffi();
        $input = $ffi->new('NkbBacktestRandomSlippageInput');
        $input->minimum_slippage = $minimumSlippage;
        $input->maximum_slippage = $maximumSlippage;
        $input->mean = $mean;
        $input->standard_deviation = $standardDeviation;
        $input->uniform_first = $uniformFirst;
        $input->uniform_second = $uniformSecond;
        $input->distribution = $distribution;
        $output = $ffi->new('double[1]');
        $status = $ffi->nkb_backtest_sample_random_slippage(
            FFI::addr($input),
            FFI::addr($output[0]),
        );
        $this->assertSuccess($status, 'random slippage sampling');

        return (float) $output[0];
    }

    public function backtestRealizedProfitLoss(
        float $entryPrice,
        float $exitPrice,
        float $quantity,
        float $pnlMultiplier,
        bool $isLong,
    ): float {
        $ffi = $this->ffi();
        $input = $ffi->new('NkbBacktestProfitLossInput');
        $input->entry_price = $entryPrice;
        $input->exit_price = $exitPrice;
        $input->quantity = $quantity;
        $input->pnl_multiplier = $pnlMultiplier;
        $input->is_long = $isLong ? 1 : 0;
        $output = $ffi->new('double[1]');
        $status = $ffi->nkb_backtest_realized_profit_loss(
            FFI::addr($input),
            FFI::addr($output[0]),
        );
        if ($status === 3) {
            throw new UnexpectedValueException('Realized profit/loss calculation overflowed.');
        }
        $this->assertSuccess($status, 'realized profit/loss calculation');

        return (float) $output[0];
    }

    public function backtestCashFlowAmount(
        float $amountPerUnit,
        float $quantity,
        bool $isLong,
    ): float {
        $ffi = $this->ffi();
        $input = $ffi->new('NkbBacktestCashFlowInput');
        $input->amount_per_unit = $amountPerUnit;
        $input->quantity = $quantity;
        $input->is_long = $isLong ? 1 : 0;
        $output = $ffi->new('double[1]');
        $status = $ffi->nkb_backtest_cash_flow_amount(
            FFI::addr($input),
            FFI::addr($output[0]),
        );
        if ($status === 3) {
            throw new UnexpectedValueException('Cash-flow amount calculation overflowed.');
        }
        $this->assertSuccess($status, 'cash-flow amount calculation');

        return (float) $output[0];
    }

    /**
     * @return array{eligible: bool, amount: float}
     */
    public function backtestEvaluateCashFlow(
        bool $includeCashFlows,
        bool $isDividendAdjustment,
        ?int $exDateTimestampMicros,
        int $availableAtTimestampMicros,
        int $candleTimestampMicros,
        int $status,
        bool $alreadyProcessed,
        ?float $quantity,
        float $amountPerUnit,
        bool $isLong,
    ): array {
        $ffi = $this->ffi();
        $input = $ffi->new('NkbBacktestCashFlowEligibilityInput');
        $input->include_cash_flows = $includeCashFlows ? 1 : 0;
        $input->event_type = $isDividendAdjustment ? 1 : 0;
        $input->has_ex_date = $exDateTimestampMicros === null ? 0 : 1;
        $input->ex_date_timestamp_micros = $exDateTimestampMicros ?? 0;
        $input->available_timestamp_micros = $availableAtTimestampMicros;
        $input->candle_timestamp_micros = $candleTimestampMicros;
        $input->status = $status;
        $input->already_processed = $alreadyProcessed ? 1 : 0;
        $input->has_open_position = $quantity === null ? 0 : 1;
        $input->amount_per_unit = $amountPerUnit;
        $input->quantity = $quantity ?? 0.0;
        $input->is_long = $isLong ? 1 : 0;
        $output = $ffi->new('NkbBacktestCashFlowEligibilityResult');
        $nativeStatus = $ffi->nkb_backtest_evaluate_cash_flow(
            FFI::addr($input),
            FFI::addr($output),
        );
        if ($nativeStatus === 3) {
            throw new UnexpectedValueException('Cash-flow amount calculation overflowed.');
        }
        $this->assertSuccess($nativeStatus, 'cash-flow eligibility');

        return [
            'eligible' => $output->is_eligible === 1,
            'amount' => (float) $output->amount,
        ];
    }

    /**
     * @param  list<array{quantity: float, price: float, timestamp: int}>  $entryLots
     * @return array{
     *     notionalDays: float,
     *     consumedQuantities: list<float>,
     *     remainingEntryLots: list<array{quantity: float, price: float, timestamp: int}>
     * }
     */
    public function backtestConsumeEntryNotionalDays(
        array $entryLots,
        float $exitQuantity,
        int $exitTimestamp,
    ): array {
        if (! array_is_list($entryLots) || count($entryLots) > 1_000_000) {
            throw new InvalidArgumentException('Entry fills must be a list of at most 1,000,000 lots.');
        }

        $ffi = $this->ffi();
        $count = count($entryLots);
        $lots = $count > 0 ? $ffi->new("NkbBacktestEntryLot[{$count}]") : null;
        foreach ($entryLots as $index => $lot) {
            $lots[$index]->quantity = $lot['quantity'];
            $lots[$index]->price = $lot['price'];
            $lots[$index]->timestamp = $lot['timestamp'];
        }
        $consumed = $count > 0 ? $ffi->new("double[{$count}]") : null;
        $remainingLots = $count > 0 ? $ffi->new("NkbBacktestEntryLot[{$count}]") : null;
        $notionalDays = $ffi->new('double[1]');
        $status = $ffi->nkb_backtest_consume_entry_notional_days(
            $lots === null ? null : FFI::addr($lots[0]),
            $count,
            $exitQuantity,
            $exitTimestamp,
            FFI::addr($notionalDays[0]),
            $consumed === null ? null : FFI::addr($consumed[0]),
            $remainingLots === null ? null : FFI::addr($remainingLots[0]),
        );
        if ($status === 11) {
            throw new InvalidArgumentException('An exit fill cannot precede its entry fill.');
        }
        if ($status === 12) {
            throw new InvalidArgumentException('Exit quantity exceeds the remaining entry fill quantities.');
        }
        if ($status === 3) {
            throw new UnexpectedValueException('Entry notional-day calculation overflowed.');
        }
        $this->assertSuccess($status, 'entry notional-day calculation');

        $consumedQuantities = [];
        $remainingEntryLots = [];
        for ($index = 0; $index < $count; $index++) {
            $consumedQuantities[] = (float) $consumed[$index];
            $remainingEntryLots[] = [
                'quantity' => (float) $remainingLots[$index]->quantity,
                'price' => (float) $remainingLots[$index]->price,
                'timestamp' => (int) $remainingLots[$index]->timestamp,
            ];
        }

        return [
            'notionalDays' => (float) $notionalDays[0],
            'consumedQuantities' => $consumedQuantities,
            'remainingEntryLots' => $remainingEntryLots,
        ];
    }

    /**
     * @param  list<TradeCostComponentConfig>  $components
     * @param  list<bool>  $chargeOrder
     * @param  list<bool>  $applies
     * @return list<float>
     */
    public function tradeCosts(
        array $components,
        array $chargeOrder,
        array $applies,
        float $quantity,
        float $valueBasis,
    ): array {
        $count = count($components);
        if ($count === 0) {
            return [];
        }

        if ($count !== count($chargeOrder) || $count !== count($applies)) {
            throw new RuntimeException('Native trade-cost inputs have inconsistent component counts.');
        }

        $ffi = $this->ffi();
        $rates = $ffi->new("double[{$count}]");
        $methods = $ffi->new("int32_t[{$count}]");
        $enabled = $ffi->new("int32_t[{$count}]");
        $chargeOrderInput = $ffi->new("int32_t[{$count}]");
        foreach ($components as $index => $component) {
            $rates[$index] = $component->rate;
            $methods[$index] = match ($component->method) {
                'per_order' => 0,
                'transaction_value_percent' => 1,
                'per_quantity' => 2,
                'daily_notional_percent' => 3,
                default => throw new UnexpectedValueException("Unsupported native trade-cost method: {$component->method}."),
            };
            $enabled[$index] = $component->enabled && $applies[$index] ? 1 : 0;
            $chargeOrderInput[$index] = $chargeOrder[$index] ? 1 : 0;
        }

        $output = $ffi->new("double[{$count}]");
        $status = $ffi->nkb_trade_costs(
            FFI::addr($rates[0]),
            FFI::addr($methods[0]),
            FFI::addr($enabled[0]),
            FFI::addr($chargeOrderInput[0]),
            $count,
            $quantity,
            $valueBasis,
            FFI::addr($output[0]),
        );
        $this->assertSuccess($status, 'trade-cost calculation');

        $costs = [];
        for ($index = 0; $index < $count; $index++) {
            $costs[] = (float) $output[$index];
        }

        return $costs;
    }

    /**
     * @param  list<TradeCostComponentConfig>  $components
     * @param  list<bool>  $alreadyCharged
     * @return array{costs: list<float>, applies: list<bool>, newlyCharged: list<bool>}
     */
    public function backtestTransactionCosts(
        array $components,
        array $alreadyCharged,
        string $side,
        float $positionQuantity,
        float $quantityMultiplier,
        float $executionPrice,
    ): array {
        $count = count($components);
        if ($count !== count($alreadyCharged) || ! in_array($side, ['entry', 'exit'], true)) {
            throw new InvalidArgumentException('Native transaction-cost inputs are inconsistent.');
        }
        if ($count === 0) {
            return ['costs' => [], 'applies' => [], 'newlyCharged' => []];
        }

        $ffi = $this->ffi();
        $rates = $ffi->new("double[{$count}]");
        $methods = $ffi->new("int32_t[{$count}]");
        $enabled = $ffi->new("int32_t[{$count}]");
        $appliesTo = $ffi->new("int32_t[{$count}]");
        $alreadyChargedInput = $ffi->new("int32_t[{$count}]");
        foreach ($components as $index => $component) {
            if (! in_array($component->method, ['per_order', 'transaction_value_percent', 'per_quantity'], true)) {
                throw new InvalidArgumentException("Unsupported transaction cost method: {$component->method}.");
            }
            $rates[$index] = $component->rate;
            $methods[$index] = match ($component->method) {
                'per_order' => 0,
                'transaction_value_percent' => 1,
                'per_quantity' => 2,
                default => throw new UnexpectedValueException("Unsupported native trade-cost method: {$component->method}."),
            };
            $enabled[$index] = $component->enabled ? 1 : 0;
            $appliesTo[$index] = match ($component->appliesTo) {
                'both' => 0,
                'entry' => 1,
                'exit' => 2,
                default => throw new UnexpectedValueException("Unsupported native trade-cost side: {$component->appliesTo}."),
            };
            $alreadyChargedInput[$index] = $alreadyCharged[$index] ? 1 : 0;
        }

        $costs = $ffi->new("double[{$count}]");
        $applies = $ffi->new("int32_t[{$count}]");
        $newlyCharged = $ffi->new("int32_t[{$count}]");
        $status = $ffi->nkb_backtest_transaction_costs(
            FFI::addr($rates[0]),
            FFI::addr($methods[0]),
            FFI::addr($enabled[0]),
            FFI::addr($appliesTo[0]),
            FFI::addr($alreadyChargedInput[0]),
            $count,
            $side === 'entry' ? 0 : 1,
            $positionQuantity,
            $quantityMultiplier,
            $executionPrice,
            FFI::addr($costs[0]),
            FFI::addr($applies[0]),
            FFI::addr($newlyCharged[0]),
        );
        $this->assertSuccess($status, 'transaction-cost calculation');

        $result = ['costs' => [], 'applies' => [], 'newlyCharged' => []];
        for ($index = 0; $index < $count; $index++) {
            $result['costs'][] = (float) $costs[$index];
            $result['applies'][] = $applies[$index] === 1;
            $result['newlyCharged'][] = $newlyCharged[$index] === 1;
        }

        return $result;
    }

    /**
     * @return array{reason: ?string, price: ?float, priceSource: ?string}
     */
    public function resolveBacktestExit(
        MarketPrice $candle,
        StrategySignal $signal,
        float $stopLoss,
        float $takeProfit,
        ?string $requestedReason = null,
        bool $hasOpenPosition = true,
        bool $strategyCloseRequested = false,
    ): array {
        $phase = match ($candle->intrabar_phase) {
            'open' => 0,
            'low' => 1,
            'mid_low' => 2,
            'midpoint' => 3,
            'mid_high' => 4,
            'high' => 5,
            'close' => 6,
            default => 6,
        };
        $suffix = match ($phase) {
            0 => 'open',
            1 => 'low',
            2 => 'mid_low',
            3 => 'midpoint',
            4 => 'mid_high',
            5 => 'high',
            default => 'close',
        };
        $reasonCode = match ($requestedReason) {
            null => 0,
            'stop_loss' => 1,
            'take_profit' => 2,
            'close' => 3,
            default => throw new InvalidArgumentException("Unsupported native exit reason: {$requestedReason}."),
        };
        $signalCode = match ($signal) {
            StrategySignal::Long => 1,
            StrategySignal::Short => 2,
            default => throw new InvalidArgumentException('Backtest exits require an open long or short position.'),
        };

        $ffi = $this->ffi();
        $input = $ffi->new('NkbBacktestExitInput');
        $input->phase = $phase;
        $input->mid = $this->number($candle->{$suffix});
        $input->bid = $this->number($candle->{'bid_'.$suffix});
        $input->ask = $this->number($candle->{'ask_'.$suffix});
        $input->signal = $signalCode;
        $input->stop_loss = $stopLoss;
        $input->take_profit = $takeProfit;
        $input->requested_reason = $reasonCode;
        $output = $ffi->new('NkbBacktestExitResult');

        $status = $ffi->nkb_backtest_resolve_order_exit(
            FFI::addr($input),
            $hasOpenPosition ? 1 : 0,
            $strategyCloseRequested ? 1 : 0,
            FFI::addr($output),
        );
        $this->assertSuccess($status, 'native backtest exit resolution');

        $reason = match ((int) $output->reason) {
            0 => null,
            1 => 'stop_loss',
            2 => 'take_profit',
            3 => 'close',
            default => throw new UnexpectedValueException('Native backtest returned an unsupported exit reason.'),
        };
        $source = match ((int) $output->price_source) {
            0 => null,
            1 => 'bid_'.$suffix,
            2 => 'ask_'.$suffix,
            3 => $suffix,
            4 => 'stop_loss',
            5 => 'take_profit',
            default => throw new UnexpectedValueException('Native backtest returned an unsupported price source.'),
        };

        return [
            'reason' => $reason,
            'price' => $output->has_price ? (float) $output->price : null,
            'priceSource' => $source,
        ];
    }

    public function resolveBacktestLimitEntry(
        ?float $pointPrice,
        float $limitPrice,
        bool $isBuy,
        bool $isOpen,
    ): ?float {
        $ffi = $this->ffi();
        $input = $ffi->new('NkbBacktestLimitEntryInput');
        $input->has_point_price = $pointPrice === null ? 0 : 1;
        $input->point_price = $pointPrice ?? 0.0;
        $input->limit_price = $limitPrice;
        $input->is_buy = $isBuy ? 1 : 0;
        $input->is_open = $isOpen ? 1 : 0;
        $output = $ffi->new('NkbBacktestLimitEntryResult');
        $status = $ffi->nkb_backtest_resolve_limit_entry(
            FFI::addr($input),
            FFI::addr($output),
        );
        $this->assertSuccess($status, 'limit-entry execution');
        if ($output->has_fill !== 0 && $output->has_fill !== 1) {
            throw new UnexpectedValueException('Native backtest returned an invalid limit-entry fill flag.');
        }

        return $output->has_fill === 1 ? (float) $output->reference_price : null;
    }

    public function capBacktestLimitExecutionPrice(
        float $executionPrice,
        float $limitPrice,
        bool $isBuy,
    ): float {
        $ffi = $this->ffi();
        $input = $ffi->new('NkbBacktestLimitExecutionInput');
        $input->execution_price = $executionPrice;
        $input->limit_price = $limitPrice;
        $input->is_buy = $isBuy ? 1 : 0;
        $output = $ffi->new('NkbBacktestLimitExecutionResult');
        $status = $ffi->nkb_backtest_limit_execution_price(
            FFI::addr($input),
            FFI::addr($output),
        );
        $this->assertSuccess($status, 'limit execution-price protection');

        return (float) $output->price;
    }

    /** @return array{price: ?float, source: string} */
    public function observeBacktestIntrabarPrice(MarketPrice $candle, string $quoteSide): array
    {
        $phase = match ($candle->intrabar_phase ?? null) {
            'open' => 0,
            'low' => 1,
            'mid_low' => 2,
            'midpoint' => 3,
            'mid_high' => 4,
            'high' => 5,
            'close' => 6,
            default => 6,
        };
        if (! in_array($quoteSide, ['bid', 'ask'], true)) {
            throw new InvalidArgumentException('Intrabar quote side must be bid or ask.');
        }

        $fields = ['open', 'low', 'mid_low', 'midpoint', 'mid_high', 'high', 'close'];
        $ffi = $this->ffi();
        $genericPrices = $ffi->new('double[7]');
        $bidPrices = $ffi->new('double[7]');
        $askPrices = $ffi->new('double[7]');
        foreach ($fields as $index => $field) {
            $genericPrices[$index] = $this->number($candle->{$field});
            $bidPrices[$index] = $this->number($candle->{'bid_'.$field});
            $askPrices[$index] = $this->number($candle->{'ask_'.$field});
        }

        $output = $ffi->new('NkbBacktestObservedPriceResult');
        $status = $ffi->nkb_backtest_observe_intrabar_price(
            $phase,
            $quoteSide === 'ask' ? 1 : 0,
            FFI::addr($genericPrices[0]),
            FFI::addr($bidPrices[0]),
            FFI::addr($askPrices[0]),
            FFI::addr($output),
        );
        $this->assertSuccess($status, 'intrabar price observation');
        if ($output->has_price !== 0 && $output->has_price !== 1) {
            throw new UnexpectedValueException('Native backtest returned an invalid observed-price flag.');
        }
        $sources = [
            ...$fields,
            ...array_map(static fn (string $field): string => 'bid_'.$field, $fields),
            ...array_map(static fn (string $field): string => 'ask_'.$field, $fields),
        ];
        $source = (int) $output->source;
        if (! isset($sources[$source])) {
            throw new UnexpectedValueException('Native backtest returned an unsupported observed-price source.');
        }

        return [
            'price' => $output->has_price === 1 ? (float) $output->price : null,
            'source' => $sources[$source],
        ];
    }

    /**
     * @return array{
     *     rejectionReason: ?string,
     *     strategyQuantity: float,
     *     requestedPositionSize: float,
     *     pnlMultiplier: float,
     *     requestedRiskAmount: float
     * }
     */
    public function prepareBacktestEntry(
        float $strategyQuantity,
        float $quantityStep,
        float $minimumQuantity,
        float $positionMultiplier,
        float $pnlPerPriceUnit,
        float $requestedEntryPrice,
        float $stopLoss,
    ): array {
        $ffi = $this->ffi();
        $input = $ffi->new('NkbBacktestEntryInput');
        $input->strategy_quantity = $strategyQuantity;
        $input->quantity_step = $quantityStep;
        $input->minimum_quantity = $minimumQuantity;
        $input->position_multiplier = $positionMultiplier;
        $input->pnl_per_price_unit = $pnlPerPriceUnit;
        $input->requested_entry_price = $requestedEntryPrice;
        $input->stop_loss = $stopLoss;
        $output = $ffi->new('NkbBacktestEntryResult');

        $status = $ffi->nkb_backtest_prepare_entry(FFI::addr($input), FFI::addr($output));
        $this->assertSuccess($status, 'native backtest entry preparation');

        $rejectionReason = match ((int) $output->rejection_reason) {
            0 => null,
            1 => 'below_minimum_quantity',
            default => throw new UnexpectedValueException('Native backtest returned an unsupported entry rejection reason.'),
        };

        return [
            'rejectionReason' => $rejectionReason,
            'strategyQuantity' => (float) $output->strategy_quantity,
            'requestedPositionSize' => (float) $output->requested_position_size,
            'pnlMultiplier' => (float) $output->pnl_multiplier,
            'requestedRiskAmount' => (float) $output->requested_risk_amount,
        ];
    }

    /** @return array{hasSufficientCapital: bool, requiredInitialMargin: float} */
    public function checkBacktestInitialMargin(
        float $positionSize,
        float $entryPrice,
        float $initialMarginRate,
        float $availableCapital,
    ): array {
        $ffi = $this->ffi();
        $input = $ffi->new('NkbBacktestMarginInput');
        $input->position_size = $positionSize;
        $input->entry_price = $entryPrice;
        $input->initial_margin_rate = $initialMarginRate;
        $input->available_capital = $availableCapital;
        $output = $ffi->new('NkbBacktestMarginResult');

        $status = $ffi->nkb_backtest_check_margin(FFI::addr($input), FFI::addr($output));
        $this->assertSuccess($status, 'native initial-margin check');

        return [
            'hasSufficientCapital' => (bool) $output->has_sufficient_capital,
            'requiredInitialMargin' => (float) $output->required_initial_margin,
        ];
    }

    /**
     * @return array{
     *     entryPrice: float,
     *     positionSize: float,
     *     riskAmount: float,
     *     remainingEntryQuantity: float,
     *     remainingPositionSize: float,
     *     fillRatio: float,
     *     status: string
     * }
     */
    public function backtestRecordEntryFill(
        float $previousEntryPrice,
        float $previousPositionSize,
        float $previousRemainingPositionSize,
        float $remainingEntryQuantity,
        float $fillQuantity,
        float $fillPrice,
        float $stopLoss,
        float $pnlMultiplier,
    ): array {
        $ffi = $this->ffi();
        $input = $ffi->new('NkbBacktestEntryFillInput');
        $input->previous_entry_price = $previousEntryPrice;
        $input->previous_position_size = $previousPositionSize;
        $input->previous_remaining_position_size = $previousRemainingPositionSize;
        $input->remaining_entry_quantity = $remainingEntryQuantity;
        $input->fill_quantity = $fillQuantity;
        $input->fill_price = $fillPrice;
        $input->stop_loss = $stopLoss;
        $input->pnl_multiplier = $pnlMultiplier;
        $output = $ffi->new('NkbBacktestEntryFillResult');

        $status = $ffi->nkb_backtest_record_entry_fill(
            FFI::addr($input),
            FFI::addr($output),
        );
        $this->assertSuccess($status, 'entry-fill accounting');

        return [
            'entryPrice' => (float) $output->entry_price,
            'positionSize' => (float) $output->position_size,
            'riskAmount' => (float) $output->risk_amount,
            'remainingEntryQuantity' => (float) $output->remaining_entry_quantity,
            'remainingPositionSize' => (float) $output->remaining_position_size,
            'fillRatio' => (float) $output->fill_ratio,
            'status' => match ((int) $output->is_filled) {
                0 => 'partially_filled',
                1 => 'filled',
                default => throw new UnexpectedValueException('Native backtest returned an unsupported entry-fill status.'),
            },
        ];
    }

    /**
     * @return array{
     *     adverse: ?array{price: float, source: string},
     *     favorable: ?array{price: float, source: string},
     *     stopLoss: ?float,
     *     takeProfit: ?float
     * }
     */
    public function backtestUpdateExcursionExtremes(
        bool $isLong,
        float $bidLow,
        float $bidHigh,
        float $askLow,
        float $askHigh,
        float $low,
        float $high,
        ?float $previousAdverse,
        ?float $previousFavorable,
        ?float $observedPrice = null,
        float $stopLoss = 0.0,
        float $takeProfit = 0.0,
        ?float $previousStopLossDistance = null,
        ?float $previousTakeProfitDistance = null,
    ): array {
        $ffi = $this->ffi();
        $input = $ffi->new('NkbBacktestExcursionInput');
        $input->is_long = $isLong ? 1 : 0;
        $input->bid_low = $bidLow;
        $input->bid_high = $bidHigh;
        $input->ask_low = $askLow;
        $input->ask_high = $askHigh;
        $input->low = $low;
        $input->high = $high;
        $input->has_adverse_extreme = $previousAdverse === null ? 0 : 1;
        $input->adverse_extreme = $previousAdverse ?? 0.0;
        $input->has_favorable_extreme = $previousFavorable === null ? 0 : 1;
        $input->favorable_extreme = $previousFavorable ?? 0.0;
        $input->has_observed_price = $observedPrice === null ? 0 : 1;
        $input->observed_price = $observedPrice ?? 0.0;
        $input->stop_loss = $stopLoss;
        $input->take_profit = $takeProfit;
        $input->has_stop_loss_distance = $previousStopLossDistance === null ? 0 : 1;
        $input->stop_loss_distance = $previousStopLossDistance ?? 0.0;
        $input->has_take_profit_distance = $previousTakeProfitDistance === null ? 0 : 1;
        $input->take_profit_distance = $previousTakeProfitDistance ?? 0.0;
        $output = $ffi->new('NkbBacktestExcursionResult');
        $status = $ffi->nkb_backtest_update_excursion_extremes(
            FFI::addr($input),
            FFI::addr($output),
        );
        $this->assertSuccess($status, 'excursion-extreme update');

        $source = static fn (int $value): string => match ($value) {
            0 => 'low',
            1 => 'high',
            2 => 'bid_low',
            3 => 'bid_high',
            4 => 'ask_low',
            5 => 'ask_high',
            default => throw new UnexpectedValueException('Native backtest returned an unsupported excursion price source.'),
        };

        return [
            'adverse' => $output->update_adverse === 1
                ? ['price' => (float) $output->adverse_price, 'source' => $source($output->adverse_source)]
                : null,
            'favorable' => $output->update_favorable === 1
                ? ['price' => (float) $output->favorable_price, 'source' => $source($output->favorable_source)]
                : null,
            'stopLoss' => $output->update_stop_loss === 1 ? (float) $output->stop_loss_distance : null,
            'takeProfit' => $output->update_take_profit === 1 ? (float) $output->take_profit_distance : null,
        ];
    }

    /**
     * @param  list<float>  $tradeCosts
     * @return array{
     *     grossProfitLoss: float,
     *     netProfitLoss: float,
     *     realizedProfitLoss: float,
     *     grossRealizedProfitLoss: float,
     *     totalCosts: float,
     *     remainingPositionSize: float,
     *     closedPositionSize: float,
     *     closePrice: float,
     *     filledQuantity: float,
     *     fillRatio: float,
     *     status: string
     * }
     */
    public function backtestRecordExitFill(
        float $entryPrice,
        float $exitPrice,
        float $quantity,
        float $pnlMultiplier,
        bool $isLong,
        float $remainingPositionSize,
        float $closedPositionSize,
        ?float $closePrice,
        float $realizedProfitLoss,
        float $grossRealizedProfitLoss,
        array $tradeCosts,
    ): array {
        $ffi = $this->ffi();
        $input = $ffi->new('NkbBacktestExitFillInput');
        $input->entry_price = $entryPrice;
        $input->exit_price = $exitPrice;
        $input->quantity = $quantity;
        $input->pnl_multiplier = $pnlMultiplier;
        $input->is_long = $isLong ? 1 : 0;
        $input->remaining_position_size = $remainingPositionSize;
        $input->closed_position_size = $closedPositionSize;
        $input->has_close_price = $closePrice === null ? 0 : 1;
        $input->close_price = $closePrice ?? 0.0;
        $input->realized_profit_loss = $realizedProfitLoss;
        $input->gross_realized_profit_loss = $grossRealizedProfitLoss;

        $costCount = count($tradeCosts);
        $costInput = $costCount > 0 ? $ffi->new("double[{$costCount}]") : null;
        foreach ($tradeCosts as $index => $cost) {
            $costInput[$index] = $cost;
        }
        $output = $ffi->new('NkbBacktestExitFillResult');

        $status = $ffi->nkb_backtest_record_exit_fill(
            FFI::addr($input),
            $costInput === null ? null : FFI::addr($costInput[0]),
            $costCount,
            FFI::addr($output),
        );
        if ($status === 3) {
            throw new UnexpectedValueException('Exit-fill accounting overflowed.');
        }
        $this->assertSuccess($status, 'exit-fill accounting');

        return [
            'grossProfitLoss' => (float) $output->gross_profit_loss,
            'netProfitLoss' => (float) $output->net_profit_loss,
            'realizedProfitLoss' => (float) $output->realized_profit_loss,
            'grossRealizedProfitLoss' => (float) $output->gross_realized_profit_loss,
            'totalCosts' => (float) $output->total_costs,
            'remainingPositionSize' => (float) $output->remaining_position_size,
            'closedPositionSize' => (float) $output->closed_position_size,
            'closePrice' => (float) $output->close_price,
            'filledQuantity' => (float) $output->filled_quantity,
            'fillRatio' => (float) $output->fill_ratio,
            'status' => match ((int) $output->is_filled) {
                0 => 'partially_filled',
                1 => 'filled',
                default => throw new UnexpectedValueException('Native backtest returned an unsupported exit-fill status.'),
            },
        ];
    }

    /** @param list<float> $adjustments */
    public function backtestApplyCapitalAdjustments(
        float $currentCapital,
        array $adjustments,
    ): float {
        $count = count($adjustments);
        $ffi = $this->ffi();
        $input = $count > 0 ? $ffi->new("double[{$count}]") : null;
        foreach ($adjustments as $index => $adjustment) {
            $input[$index] = $adjustment;
        }
        $output = $ffi->new('double[1]');
        $status = $ffi->nkb_backtest_apply_capital_adjustments(
            $currentCapital,
            $input === null ? null : FFI::addr($input[0]),
            $count,
            FFI::addr($output[0]),
        );
        if ($status === 3) {
            throw new UnexpectedValueException('Capital accounting overflowed.');
        }
        $this->assertSuccess($status, 'capital accounting');

        return (float) $output[0];
    }

    /**
     * @param  list<float>  $currentTotals
     * @param  list<float>  $costs
     * @return list<float>
     */
    public function backtestAccumulateTradeCostTotals(
        array $currentTotals,
        array $costs,
    ): array {
        if (! array_is_list($currentTotals)
            || ! array_is_list($costs)
            || $currentTotals === []
            || count($currentTotals) !== count($costs)) {
            throw new RuntimeException('Native trade-cost totals require matching non-empty inputs.');
        }

        $count = count($currentTotals);
        $ffi = $this->ffi();
        $totalsInput = $ffi->new("double[{$count}]");
        $costsInput = $ffi->new("double[{$count}]");
        $output = $ffi->new("double[{$count}]");
        foreach ($currentTotals as $index => $total) {
            $totalsInput[$index] = $total;
            $costsInput[$index] = $costs[$index];
        }

        $status = $ffi->nkb_backtest_accumulate_cost_totals(
            FFI::addr($totalsInput[0]),
            FFI::addr($costsInput[0]),
            $count,
            FFI::addr($output[0]),
        );
        if ($status === 3) {
            throw new UnexpectedValueException('Trade-cost total accumulation overflowed.');
        }
        $this->assertSuccess($status, 'trade-cost total accumulation');

        $updatedTotals = [];
        for ($index = 0; $index < $count; $index++) {
            $updatedTotals[] = (float) $output[$index];
        }

        return $updatedTotals;
    }

    /**
     * @param  Vec<PortfolioCapitalEvent>  $events
     * @return list<int>
     */
    public function sortPortfolioEvents(Vec $events, bool $portfolioOrdering): array
    {
        $count = $events->count();
        if ($count === 0) {
            return [];
        }

        $pairs = array_values(array_unique(array_map(
            static fn ($event): string => $event->pair,
            $events->toArray(),
        )));
        sort($pairs, SORT_STRING);
        $pairRanks = array_flip($pairs);

        $ffi = $this->ffi();
        $input = $ffi->new("NkbPortfolioSortEvent[{$count}]");
        foreach ($events as $index => $event) {
            $dateKey = (int) str_replace(['-', ' ', ':'], '', $event->date);
            $input[$index]->date_key = $dateKey;
            $input[$index]->pair_rank = $pairRanks[$event->pair];
            $input[$index]->order_id = $event->orderId;
            $input[$index]->sequence = $event->sequence;
            $input[$index]->is_exit = $event->isExit ? 1 : 0;
            $input[$index]->is_entry_fill = $event->isEntryFill ? 1 : 0;
        }

        $output = $ffi->new("uint64_t[{$count}]");
        $status = $ffi->nkb_sort_portfolio_events(
            FFI::addr($input[0]),
            $count,
            FFI::addr($output[0]),
            $portfolioOrdering ? 1 : 0,
        );
        $this->assertSuccess($status, 'portfolio event ordering');

        $indices = [];
        for ($index = 0; $index < $count; $index++) {
            $indices[] = (int) $output[$index];
        }

        return $indices;
    }

    private function ffi(): FFI
    {
        if ($this->ffi !== null) {
            return $this->ffi;
        }
        if (! extension_loaded('FFI')) {
            throw new RuntimeException('Native backtest kernels require the PHP FFI extension, but it is not loaded.');
        }

        $library = $this->setting('native.library');
        if (! is_string($library) || $library === '' || ! is_file($library) || ! is_readable($library)) {
            throw new RuntimeException('Native backtest library is missing or unreadable; build the native/ CMake project first.');
        }

        $declarations = <<<'CDEF'
            typedef struct {
                double open; double high; double low; double close;
                double bid_open; double bid_high; double bid_low; double bid_close;
                double ask_open; double ask_high; double ask_low; double ask_close;
                double volume; int32_t volume_type;
            } NkbCandle;
            typedef struct {
                NkbCandle candle; char timestamp[32]; int64_t timestamp_micros;
                uint64_t id;
            } NkbBacktestInputCandle;
            typedef struct {
                int64_t id; int32_t event_type; int32_t status;
                int32_t has_ex_date; int64_t ex_date_timestamp_micros;
                int64_t available_timestamp_micros; double amount_per_unit;
            } NkbBacktestCashFlow;
            typedef struct {
                int64_t from_timestamp_micros; int64_t to_timestamp_micros;
                int32_t active_from_minute; int32_t active_until_minute;
                uint32_t excluded_weekdays_mask; double initial_capital;
                double quantity_step; double minimum_quantity;
                double quantity_multiplier; double pnl_per_price_unit;
                double initial_margin_rate; int32_t partial_fill_enabled;
                int32_t partial_fill_mode; int32_t unfilled_order_policy;
                double partial_fill_ratio; double max_participation_rate;
                int32_t slippage_enabled; int32_t slippage_mode;
                int32_t slippage_direction; int32_t slippage_distribution;
                double pip_size; double fixed_slippage; double minimum_slippage;
                double maximum_slippage; double slippage_mean;
                double slippage_standard_deviation; double base_slippage;
                double volatility_factor; double volume_impact_factor;
                double spread_factor; uint32_t random_seed;
                int32_t trade_costs_enabled; int32_t cash_flows_enabled;
                double trade_cost_rates[7]; int32_t trade_cost_methods[7];
                int32_t trade_cost_component_enabled[7];
                int32_t trade_cost_applies_to[7];
            } NkbBacktestRuntimeConfig;
            typedef struct {
                char timestamp[32]; int32_t phase; int32_t is_active;
                int32_t signal; int32_t has_stop_loss; double stop_loss;
                int32_t has_take_profit; double take_profit;
                int32_t has_quantity; double quantity; int32_t entry_status;
                int32_t rejection_reason; double mid; double source_high;
                double source_low; double bid; double ask; double volume;
                int32_t volume_type; uint64_t observation_order_id;
                int32_t has_observed_price; double observed_price;
                int32_t observed_price_source; int32_t update_adverse;
                double adverse_price; int32_t adverse_source;
                int32_t update_favorable; double favorable_price;
                int32_t favorable_source; int32_t update_stop_loss_distance;
                double stop_loss_distance; int32_t update_take_profit_distance;
                double take_profit_distance;
            } NkbBacktestRuntimeDecision;
            typedef struct {
                uint64_t id; int32_t signal; int32_t is_closed;
                char open_timestamp[32]; char close_timestamp[32];
                double entry_price; double close_price; double stop_loss;
                double take_profit; double strategy_quantity;
                double quantity_multiplier; double pnl_multiplier;
                double requested_position_size; double position_size;
                double remaining_entry_quantity; double remaining_position_size;
                double closed_position_size; double cancelled_entry_quantity;
                double cancelled_exit_quantity; double requested_risk_amount;
                double risk_amount; double requested_initial_margin;
                double capital_at_open; double capital_after_close;
                double gross_realized_profit_loss; double realized_profit_loss;
                double profit_loss; int32_t close_reason;
                int32_t entry_price_source; int32_t pending_exit_reason;
                double pending_exit_quantity;
                uint64_t first_fill_index; uint64_t fill_count;
                double trade_cost_totals[7];
                uint64_t entry_decision_index;
            } NkbBacktestRuntimeOrder;
            typedef struct {
                uint64_t order_id; int32_t kind; int32_t price_source;
                int32_t phase; int32_t reason; char timestamp[32]; double quantity;
                double requested_quantity; double remaining_quantity;
                double fill_ratio; int32_t status; double price;
                double gross_profit_loss; double net_profit_loss;
                double capital_after;
                double trade_costs[7];
            } NkbBacktestRuntimeFill;
            typedef struct {
                int64_t event_id; int32_t event_type; int32_t status;
                int64_t ex_date_timestamp_micros;
                int64_t available_timestamp_micros; uint64_t order_id;
                int64_t timestamp_micros; double quantity;
                double amount_per_unit; double amount;
            } NkbBacktestRuntimeCashFlow;
            typedef struct {
                double initial_capital; double ending_capital;
                double gross_realized_profit_loss; double realized_profit_loss;
                double total_trade_costs; double total_cash_flows;
                uint64_t processed_event_count; uint64_t order_count;
                uint64_t fill_count; uint64_t cash_flow_count;
            } NkbBacktestRuntimeResult;
            typedef struct {
                int32_t phase; double mid; double source_high; double source_low;
                double bid; double ask;
                double volume; double cumulative_volume; int32_t volume_type;
            } NkbIntrabarPoint;
            typedef struct {
                double final_equity;
                double maximum_drawdown_percent;
                double maximum_drawdown_amount;
            } NkbMonteCarloResult;
            typedef struct {
                int32_t phase; double mid; double bid; double ask;
                int32_t signal; double stop_loss; double take_profit;
                int32_t requested_reason;
            } NkbBacktestExitInput;
            typedef struct {
                int32_t reason; int32_t has_price; double price;
                int32_t price_source;
            } NkbBacktestExitResult;
            typedef struct {
                int32_t has_point_price; double point_price; double limit_price;
                int32_t is_buy; int32_t is_open;
            } NkbBacktestLimitEntryInput;
            typedef struct {
                int32_t has_fill; double reference_price;
            } NkbBacktestLimitEntryResult;
            typedef struct {
                double execution_price; double limit_price; int32_t is_buy;
            } NkbBacktestLimitExecutionInput;
            typedef struct { double price; } NkbBacktestLimitExecutionResult;
            typedef struct {
                int32_t has_price; double price; int32_t source;
            } NkbBacktestObservedPriceResult;
            typedef struct {
                double strategy_quantity; double quantity_step; double minimum_quantity;
                double position_multiplier; double pnl_per_price_unit;
                double requested_entry_price; double stop_loss;
            } NkbBacktestEntryInput;
            typedef struct {
                int32_t rejection_reason; double strategy_quantity;
                double requested_position_size; double pnl_multiplier;
                double requested_risk_amount;
            } NkbBacktestEntryResult;
            typedef struct {
                double position_size; double entry_price;
                double initial_margin_rate; double available_capital;
            } NkbBacktestMarginInput;
            typedef struct {
                double filled_quantity; double pip_size; double base_slippage;
                double volatility_factor; double volume_impact_factor;
                double spread_factor; double maximum_slippage;
                double source_high; double source_low; double volume;
                double bid_open; double ask_open; double bid_close; double ask_close;
                int32_t volume_type; int32_t is_entry;
            } NkbDynamicSlippageInput;
            typedef struct {
                double reference_price; double slippage_pips;
                double pip_size; int32_t is_buy;
            } NkbBacktestSlippageInput;
            typedef struct {
                double minimum_slippage; double maximum_slippage;
                double mean; double standard_deviation;
                double uniform_first; double uniform_second;
                int32_t distribution;
            } NkbBacktestRandomSlippageInput;
            typedef struct {
                double entry_price; double exit_price; double quantity;
                double pnl_multiplier; int32_t is_long;
            } NkbBacktestProfitLossInput;
            typedef struct {
                double amount_per_unit; double quantity; int32_t is_long;
            } NkbBacktestCashFlowInput;
            typedef struct {
                int32_t include_cash_flows; int32_t event_type; int32_t has_ex_date;
                int64_t ex_date_timestamp_micros; int64_t available_timestamp_micros;
                int64_t candle_timestamp_micros; int32_t status;
                int32_t already_processed; int32_t has_open_position;
                double amount_per_unit; double quantity; int32_t is_long;
            } NkbBacktestCashFlowEligibilityInput;
            typedef struct {
                int32_t is_eligible; double amount;
            } NkbBacktestCashFlowEligibilityResult;
            typedef struct {
                double quantity; double price; int64_t timestamp;
            } NkbBacktestEntryLot;
            typedef struct {
                int32_t has_sufficient_capital; double required_initial_margin;
            } NkbBacktestMarginResult;
            typedef struct {
                double previous_entry_price; double previous_position_size;
                double previous_remaining_position_size;
                double remaining_entry_quantity; double fill_quantity;
                double fill_price; double stop_loss; double pnl_multiplier;
            } NkbBacktestEntryFillInput;
            typedef struct {
                int32_t is_long; double bid_low; double bid_high; double ask_low;
                double ask_high; double low; double high;
                int32_t has_adverse_extreme; double adverse_extreme;
                int32_t has_favorable_extreme; double favorable_extreme;
                int32_t has_observed_price; double observed_price;
                double stop_loss; double take_profit;
                int32_t has_stop_loss_distance; double stop_loss_distance;
                int32_t has_take_profit_distance; double take_profit_distance;
            } NkbBacktestExcursionInput;
            typedef struct {
                int32_t update_adverse; double adverse_price; int32_t adverse_source;
                int32_t update_favorable; double favorable_price; int32_t favorable_source;
                int32_t update_stop_loss; double stop_loss_distance;
                int32_t update_take_profit; double take_profit_distance;
            } NkbBacktestExcursionResult;
            typedef struct {
                double entry_price; double position_size; double risk_amount;
                double remaining_entry_quantity;
                double remaining_position_size; double fill_ratio; int32_t is_filled;
            } NkbBacktestEntryFillResult;
            typedef struct {
                double entry_price; double exit_price; double quantity;
                double pnl_multiplier; int32_t is_long;
                double remaining_position_size; double closed_position_size;
                int32_t has_close_price; double close_price;
                double realized_profit_loss; double gross_realized_profit_loss;
            } NkbBacktestExitFillInput;
            typedef struct {
                double gross_profit_loss; double net_profit_loss;
                double realized_profit_loss; double gross_realized_profit_loss;
                double total_costs; double remaining_position_size;
                double closed_position_size; double close_price;
                double filled_quantity; double fill_ratio; int32_t is_filled;
            } NkbBacktestExitFillResult;
            typedef struct {
                int64_t date_key;
                uint64_t pair_rank; uint64_t order_id; uint64_t sequence;
                int32_t is_exit; int32_t is_entry_fill;
            } NkbPortfolioSortEvent;
            typedef struct {
                int32_t has_completed_fast; int64_t completed_fast;
                int32_t has_completed_slow; int64_t completed_slow;
                int64_t completed_closes[200]; uint64_t completed_close_count;
                int32_t history_initialized; int32_t pending_signal;
                char open_candle_timestamp[32]; char last_processed_close_timestamp[32];
            } NkbStrategyState;
            typedef struct {
                int32_t signal; int32_t has_stop_loss; int64_t stop_loss;
                int32_t has_take_profit; int64_t take_profit;
                int32_t has_quantity; int64_t quantity;
            } NkbStrategyDecision;
            enum {
                NKB_API_VERSION = 1,
                NKB_API_MODULE_BACKTEST = 1,
                NKB_API_MODULE_EVALUATION = 2,
                NKB_API_OPERATION_RUN = 1,
                NKB_API_OPERATION_RUN_DATABASE_BACKTEST = 2,
                NKB_STATUS_INVALID_CONTRACT_SPECIFICATION = 14,
                NKB_STATUS_NO_MARKET_DATA = 15
            };
            typedef struct {
                const NkbBacktestInputCandle* candles; uint64_t candle_count;
                const NkbBacktestRuntimeConfig* config;
                const NkbBacktestCashFlow* cash_flows; uint64_t cash_flow_count;
            } NkbApiBacktestRunInput;
            typedef struct {
                NkbBacktestRuntimeDecision* decisions; uint64_t decision_capacity;
                NkbBacktestRuntimeOrder* orders; uint64_t order_capacity;
                NkbBacktestRuntimeFill* fills; uint64_t fill_capacity;
                NkbBacktestRuntimeCashFlow* cash_flow_events;
                uint64_t cash_flow_event_capacity;
                NkbBacktestRuntimeResult* result;
            } NkbApiBacktestRunOutput;
            typedef struct {
                const char* host; const char* username; const char* password;
                const char* database; uint32_t port; uint64_t market_pair_id;
                uint64_t timeframe_type_id; const char* from; const char* to;
                NkbBacktestRuntimeConfig config;
            } NkbApiDatabaseBacktestRunInput;
            typedef struct {
                NkbBacktestInputCandle* candles; uint64_t candle_count;
                NkbBacktestRuntimeDecision* decisions; uint64_t decision_count;
                NkbBacktestRuntimeOrder* orders; uint64_t order_count;
                NkbBacktestRuntimeFill* fills; uint64_t fill_count;
                NkbBacktestRuntimeCashFlow* cash_flow_events;
                uint64_t cash_flow_event_count;
                NkbBacktestRuntimeResult result; double contract_size;
                double tick_size; double tick_value; double minimum_quantity;
                double quantity_step; double initial_margin_rate;
                int32_t quantity_unit;
            } NkbApiDatabaseBacktestRunOutput;
            typedef struct {
                const double* profit_loss; const double* capital_at_open;
                uint64_t trade_count; uint64_t simulation_count;
                uint64_t trades_per_simulation; int32_t method;
                int32_t risk_model; double initial_capital; uint32_t random_seed;
            } NkbApiMonteCarloInput;
            typedef struct {
                NkbMonteCarloResult* results; uint64_t result_capacity;
            } NkbApiMonteCarloOutput;
            typedef struct {
                uint32_t version; uint32_t module; uint32_t operation;
                const void* input; uint64_t input_size;
            } NkbApiRequest;
            typedef struct {
                int32_t status; void* output; uint64_t output_capacity;
                uint64_t output_size;
            } NkbApiResponse;
            int32_t nikaido_execute(const NkbApiRequest*, NkbApiResponse*);
            uint32_t nkb_abi_version(void);
            int32_t nkb_build_intrabar(const NkbCandle*, uint64_t, NkbIntrabarPoint*, uint64_t);
            int32_t nkb_monte_carlo(const double*, const double*, uint64_t, uint64_t, uint64_t, int32_t, int32_t, double, uint32_t, NkbMonteCarloResult*);
            int32_t nkb_fill_quantity(double, double, double, double, int32_t, double*);
            int32_t nkb_backtest_candle_capacity(int32_t, double, int32_t, double, double*);
            int32_t nkb_trade_costs(const double*, const int32_t*, const int32_t*, const int32_t*, uint64_t, double, double, double*);
            int32_t nkb_backtest_transaction_costs(const double*, const int32_t*, const int32_t*, const int32_t*, const int32_t*, uint64_t, int32_t, double, double, double, double*, int32_t*, int32_t*);
            int32_t nkb_backtest_resolve_exit(const NkbBacktestExitInput*, NkbBacktestExitResult*);
                        int32_t nkb_backtest_resolve_order_exit(const NkbBacktestExitInput*, int32_t, int32_t, NkbBacktestExitResult*);
            int32_t nkb_backtest_resolve_limit_entry(const NkbBacktestLimitEntryInput*, NkbBacktestLimitEntryResult*);
            int32_t nkb_backtest_limit_execution_price(const NkbBacktestLimitExecutionInput*, NkbBacktestLimitExecutionResult*);
            int32_t nkb_backtest_observe_intrabar_price(int32_t, int32_t, const double*, const double*, const double*, NkbBacktestObservedPriceResult*);
            int32_t nkb_backtest_prepare_entry(const NkbBacktestEntryInput*, NkbBacktestEntryResult*);
            int32_t nkb_backtest_check_margin(const NkbBacktestMarginInput*, NkbBacktestMarginResult*);
            int32_t nkb_backtest_record_entry_fill(const NkbBacktestEntryFillInput*, NkbBacktestEntryFillResult*);
            int32_t nkb_backtest_update_excursion_extremes(const NkbBacktestExcursionInput*, NkbBacktestExcursionResult*);
            int32_t nkb_backtest_record_exit_fill(const NkbBacktestExitFillInput*, const double*, uint64_t, NkbBacktestExitFillResult*);
            int32_t nkb_backtest_apply_capital_adjustments(double, const double*, uint64_t, double*);
            int32_t nkb_backtest_accumulate_cost_totals(const double*, const double*, uint64_t, double*);
            int32_t nkb_backtest_dynamic_slippage(const NkbDynamicSlippageInput*, double*);
            int32_t nkb_backtest_apply_slippage(const NkbBacktestSlippageInput*, double*);
            int32_t nkb_backtest_sample_random_slippage(const NkbBacktestRandomSlippageInput*, double*);
            int32_t nkb_backtest_realized_profit_loss(const NkbBacktestProfitLossInput*, double*);
            int32_t nkb_backtest_cash_flow_amount(const NkbBacktestCashFlowInput*, double*);
            int32_t nkb_backtest_evaluate_cash_flow(const NkbBacktestCashFlowEligibilityInput*, NkbBacktestCashFlowEligibilityResult*);
            int32_t nkb_backtest_consume_entry_notional_days(const NkbBacktestEntryLot*, uint64_t, double, int64_t, double*, double*, NkbBacktestEntryLot*);
            int32_t nkb_sort_portfolio_events(const NkbPortfolioSortEvent*, uint64_t, uint64_t*, int32_t);
            void nkb_strategy_state_init(NkbStrategyState*);
            int32_t nkb_strategy_state_load(NkbStrategyState*, int32_t, double, int32_t, double, const double*, uint64_t, int32_t, int32_t, const char*, const char*);
            int32_t nkb_strategy_step(NkbStrategyState*, int32_t, const char*, double, double, double, int32_t, double, double, double, double, const double*, uint64_t, double, double, NkbStrategyDecision*);
            int32_t nkb_backtest_prepare_strategy(NkbStrategyState*, int32_t, const NkbCandle*, const NkbBacktestInputCandle*, uint64_t, double, double, NkbStrategyDecision*, uint64_t);
            int32_t nkb_backtest_run_v1(const NkbBacktestInputCandle*, uint64_t, const NkbBacktestRuntimeConfig*, const NkbBacktestCashFlow*, uint64_t, NkbStrategyState*, NkbBacktestRuntimeDecision*, uint64_t, NkbBacktestRuntimeOrder*, uint64_t, NkbBacktestRuntimeFill*, uint64_t, NkbBacktestRuntimeCashFlow*, uint64_t, NkbBacktestRuntimeResult*);
            CDEF;

        if (ini_get('ffi.enable') === 'preload' && PHP_SAPI !== 'cli') {
            try {
                $ffi = FFI::scope('nikaido_native');
            } catch (FfiException $scopeException) {
                throw new RuntimeException(
                    'PHP FFI is restricted. Configure ffi.enable=preload and opcache.preload to native/platform/ffi/preload.php for this PHP SAPI, then restart it. For PHP-FPM, also set opcache.preload_user to the FPM pool user.',
                    previous: $scopeException,
                );
            }
        } else {
            $ffi = FFI::cdef($declarations, $library);
        }

        if ($ffi->nkb_abi_version() !== self::ABI_VERSION) {
            throw new RuntimeException('Native backtest library ABI version does not match the PHP adapter.');
        }
        $this->ffi = $ffi;

        return $ffi;
    }

    private function writeCandle(CData $target, MarketPrice $candle): void
    {
        foreach ([
            'open', 'high', 'low', 'close',
            'bid_open', 'bid_high', 'bid_low', 'bid_close',
            'ask_open', 'ask_high', 'ask_low', 'ask_close', 'volume',
        ] as $field) {
            $target->{$field} = $this->number($candle->{$field});
        }
        $target->volume_type = match ($candle->volume_type) {
            'traded' => 1,
            'tick' => 2,
            null => 0,
            default => 3,
        };
    }

    /** @return list<float> */
    private function nativeDoubleArray(CData $values, int $count): array
    {
        $result = [];
        for ($index = 0; $index < $count; $index++) {
            $result[] = (float) $values[$index];
        }

        return $result;
    }

    private function nullableNativeNumber(float $value): ?float
    {
        return is_finite($value) ? $value : null;
    }

    private function timestampMicros(\DateTimeInterface $timestamp): int
    {
        return ($timestamp->getTimestamp() * 1_000_000) + (int) $timestamp->format('u');
    }

    private function number(mixed $value): float
    {
        return is_numeric($value) && is_finite((float) $value) ? (float) $value : NAN;
    }

    private function strategyDecision(CData $output): StrategyDecision
    {
        $signal = match ((int) $output->signal) {
            0 => StrategySignal::None,
            1 => StrategySignal::Long,
            2 => StrategySignal::Short,
            default => throw new UnexpectedValueException('Native strategy returned an unsupported signal value.'),
        };

        return new StrategyDecision(
            $signal,
            $output->has_stop_loss ? (float) ((int) $output->stop_loss / 100_000_000) : null,
            $output->has_take_profit ? (float) ((int) $output->take_profit / 100_000_000) : null,
            $output->has_quantity ? (float) ((int) $output->quantity / 100_000_000) : null,
        );
    }

    private function optionalFiniteNumber(mixed $value, string $field): ?float
    {
        if ($value === null) {
            return null;
        }
        if (! is_numeric($value) || ! is_finite((float) $value)) {
            throw new InvalidArgumentException("Strategy state {$field} must be finite when present.");
        }

        return (float) $value;
    }

    private function setting(string $key, mixed $default = null): mixed
    {
        $container = Container::getInstance();
        if ($container === null || ! $container->bound('config')) {
            return $default;
        }

        return $container->make('config')->get($key, $default);
    }

    private function assertSuccess(int $status, string $operation): void
    {
        if ($status === 0) {
            return;
        }

        $reason = match ($status) {
            1 => 'invalid input or output buffer',
            2 => 'invalid numeric value',
            3 => 'numeric overflow',
            4 => 'native internal error',
            5 => 'unsupported value',
            6 => 'invalid candle range',
            7 => 'invalid traded volume',
            8 => 'invalid bid/ask spread',
            9 => 'invalid execution price',
            10 => 'invalid profit/loss',
            11 => 'exit precedes entry',
            12 => 'insufficient entry quantity',
            13 => 'insufficient margin',
            default => 'unknown native status',
        };
        throw new UnexpectedValueException("Native {$operation} failed: {$reason} (status {$status}).");
    }
}
