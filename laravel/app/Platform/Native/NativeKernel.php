<?php

declare(strict_types=1);

namespace App\Platform\Native;

use App\Feature\Backtest\Config\TradeCostComponentConfig;
use App\Feature\Backtest\Data\MarketTypeBacktests\PortfolioCapitalEvent;
use App\Feature\Evaluation\Data\MonteCarloTrade;
use App\Feature\MarketPrice\Model\MarketPrice;
use Exact\Collection\Vec;
use FFI;
use FFI\CData;
use FFI\Exception as FfiException;
use Illuminate\Container\Container;
use InvalidArgumentException;
use Nikaido\Strategy\Enums\IntrabarPhase;
use Nikaido\Strategy\Enums\StrategySignal;
use Nikaido\Strategy\Models\StrategyDecision;
use Nikaido\Strategy\Models\StrategyExecutionContext;
use Nikaido\Strategy\Models\StrategyMarketEvent;
use RuntimeException;
use UnexpectedValueException;

final class NativeKernel
{
    private const ABI_VERSION = 28;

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

        $signal = match ((int) $output->signal) {
            0 => StrategySignal::None,
            1 => StrategySignal::Long,
            2 => StrategySignal::Short,
            default => throw new UnexpectedValueException('Native strategy returned an unsupported signal value.'),
        };
        $decision = new StrategyDecision(
            $signal,
            $output->has_stop_loss ? (float) ((int) $output->stop_loss / 100_000_000) : null,
            $output->has_take_profit ? (float) ((int) $output->take_profit / 100_000_000) : null,
            $output->has_quantity ? (float) ((int) $output->quantity / 100_000_000) : null,
        );

        return [
            'decision' => $decision,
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
     */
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
        $status = $ffi->nkb_monte_carlo(
            FFI::addr($profitLoss[0]),
            FFI::addr($capitalAtOpen[0]),
            $tradeCount,
            $simulationCount,
            $tradesPerSimulation,
            $method,
            $riskModel,
            $initialCapital,
            $randomSeed,
            FFI::addr($results[0]),
        );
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

    private function number(mixed $value): float
    {
        return is_numeric($value) && is_finite((float) $value) ? (float) $value : NAN;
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
            default => 'native internal error',
        };
        throw new UnexpectedValueException("Native {$operation} failed: {$reason} (status {$status}).");
    }
}
