<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Config;

use App\Feature\Backtest\Rules\ActiveTradingSchedule;
use DateTimeImmutable;
use Exact\Collection\Vec;
use InvalidArgumentException;

final readonly class ConfiguredPairBacktestInput
{
    /**
     * @param  Vec<int>  $excludedDays
     * @param  Option<float>  $slippagePipSize
     */
    public function __construct(
        public int $marketPairId,
        public int $timeframeTypeId,
        public float $initialCapital,
        public DateTimeImmutable $from,
        public DateTimeImmutable $to,
        public ActiveTradingSchedule $activeSchedule,
        public Vec $excludedDays,
        public FixedSlippageConfig $slippage,
        public PartialFillConfig $partialFill,
        public TradeCostConfig $tradeCosts,
        public bool $includeCashFlows = false,
        public int $cpuProcessCount = 1,
        public bool $useFundamentals = true,
        public bool $useRelatedPairs = true,
    ) {
        if ($marketPairId < 1 || $timeframeTypeId < 1) {
            throw new InvalidArgumentException('Configured backtests require positive pair and timeframe IDs.');
        }
        if (! is_finite($initialCapital) || $initialCapital <= 0) {
            throw new InvalidArgumentException('Configured backtests require positive finite initial capital.');
        }
        if ($cpuProcessCount < 1 || $cpuProcessCount > 64) {
            throw new InvalidArgumentException('Configured backtests require a CPU process count from 1 to 64.');
        }
        if ($from > $to) {
            throw new InvalidArgumentException('The configured backtest start must not be after its end.');
        }
        foreach ($excludedDays as $day) {
            if (! is_int($day) || $day < 1 || $day > 7) {
                throw new InvalidArgumentException('Excluded days must be ISO-8601 weekday numbers from 1 to 7.');
            }
        }
    }

    /**
     * Adapt validated HTTP input or persisted run configuration into typed values.
     *
     * @param array{
     *     market_pair_id: int|string,
     *     timeframe_type_id: int|string,
     *     initial_capital: int|float|string,
     *     from: string,
     *     to: string,
     *     active_from: string|false,
     *     active_until: string|false,
     *     excluded_days?: list<int|string>,
     *     slippage_enabled?: bool|string,
     *     slippage_pips?: int|float|string|null,
     *     fixed_slippage?: int|float|string|null,
     *     slippage_pip_size?: int|float|string|null,
     *     slippage_mode?: 'fixed'|'dynamic'|'random',
     *     slippage_direction?: 'adverse_only'|'random',
     *     slippage_unit?: 'pips',
     *     base_slippage?: int|float|string|null,
     *     volatility_factor?: int|float|string|null,
     *     volume_impact_factor?: int|float|string|null,
     *     spread_factor?: int|float|string|null,
     *     maximum_slippage?: int|float|string|null,
     *     minimum_slippage?: int|float|string|null,
     *     distribution?: 'uniform'|'normal',
     *     mean?: int|float|string|null,
     *     standard_deviation?: int|float|string|null,
     *     random_seed?: int|string|null,
     *     partial_fill_enabled?: bool|string,
     *     partial_fill_mode?: 'fixed'|'volume',
     *     partial_fill_ratio?: int|float|string|null,
     *     max_participation_rate?: int|float|string|null,
     *     volume_source?: 'traded_volume',
     *     execution_volume_period?: 'candle',
     *     unfilled_order_policy?: 'keep'|'cancel',
     *     trade_costs?: array<string, mixed>,
     *     decision_mode?: string,
     *     max_gross_leverage?: int|float|string|null,
     *     include_cash_flows?: bool|string,
     *     cpu_process_count?: int|string,
     *     use_fundamentals?: bool|string,
     *     use_related_pairs?: bool|string,
     * } $input
     */
    public static function fromArray(array $input): self
    {
        if (($input['decision_mode'] ?? null) === 'portfolio_target'
            || array_key_exists('max_gross_leverage', $input)) {
            throw new InvalidArgumentException('Portfolio target mode is no longer supported.');
        }

        $days = $input['excluded_days'] ?? [];
        if (! is_array($days) || ! array_is_list($days)) {
            throw new InvalidArgumentException('Configured backtest excluded days must be a list.');
        }

        return new self(
            marketPairId: (int) $input['market_pair_id'],
            timeframeTypeId: (int) $input['timeframe_type_id'],
            initialCapital: (float) $input['initial_capital'],
            from: new DateTimeImmutable($input['from']),
            to: new DateTimeImmutable($input['to']),
            activeSchedule: ActiveTradingSchedule::fromLegacyInput(
                $input['active_from'],
                $input['active_until'],
            ),
            excludedDays: Vec::fromArray(array_map('intval', $days)),
            slippage: new FixedSlippageConfig(
                enabled: filter_var($input['slippage_enabled'] ?? false, FILTER_VALIDATE_BOOLEAN),
                pips: (float) ($input['fixed_slippage'] ?? $input['slippage_pips'] ?? 0),
                pipSize: isset($input['slippage_pip_size']) ? (float) $input['slippage_pip_size'] : null,
                mode: SlippageMode::from($input['slippage_mode'] ?? SlippageMode::Fixed->value),
                direction: SlippageDirection::from($input['slippage_direction'] ?? SlippageDirection::AdverseOnly->value),
                baseSlippage: (float) ($input['base_slippage'] ?? 0),
                volatilityFactor: (float) ($input['volatility_factor'] ?? 0),
                volumeImpactFactor: (float) ($input['volume_impact_factor'] ?? 0),
                spreadFactor: (float) ($input['spread_factor'] ?? 0),
                maximumSlippage: (float) ($input['maximum_slippage'] ?? 10),
                minimumSlippage: (float) ($input['minimum_slippage'] ?? 0),
                distribution: SlippageDistribution::from($input['distribution'] ?? SlippageDistribution::Uniform->value),
                mean: (float) ($input['mean'] ?? 0),
                standardDeviation: (float) ($input['standard_deviation'] ?? 1),
                randomSeed: isset($input['random_seed']) ? (int) $input['random_seed'] : null,
                unit: $input['slippage_unit'] ?? 'pips',
            ),
            partialFill: new PartialFillConfig(
                enabled: filter_var($input['partial_fill_enabled'] ?? false, FILTER_VALIDATE_BOOLEAN),
                ratio: (float) ($input['partial_fill_ratio'] ?? 1),
                unfilledOrderPolicy: UnfilledOrderPolicy::from($input['unfilled_order_policy'] ?? UnfilledOrderPolicy::Keep->value),
                mode: PartialFillMode::from($input['partial_fill_mode'] ?? PartialFillMode::Fixed->value),
                maxParticipationRate: (float) ($input['max_participation_rate'] ?? 0.1),
                volumeSource: $input['volume_source'] ?? 'traded_volume',
                executionVolumePeriod: $input['execution_volume_period'] ?? 'candle',
            ),
            tradeCosts: TradeCostConfig::fromArray($input['trade_costs'] ?? []),
            includeCashFlows: filter_var($input['include_cash_flows'] ?? false, FILTER_VALIDATE_BOOLEAN),
            cpuProcessCount: (int) ($input['cpu_process_count'] ?? 1),
            useFundamentals: filter_var($input['use_fundamentals'] ?? true, FILTER_VALIDATE_BOOLEAN),
            useRelatedPairs: filter_var($input['use_related_pairs'] ?? true, FILTER_VALIDATE_BOOLEAN),
        );
    }
}
