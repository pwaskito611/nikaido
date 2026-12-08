<?php

declare(strict_types=1);

namespace Tests\Unit\Engine\Config;

use App\Feature\Backtest\Config\ConfiguredPairBacktestInput;
use App\Feature\Backtest\Config\PartialFillMode;
use App\Feature\Backtest\Config\UnfilledOrderPolicy;
use App\Feature\Backtest\Rules\ActiveTradingSchedule;
use Exact\Collection\Vec;
use InvalidArgumentException;
use PHPUnit\Framework\TestCase;

class ConfiguredPairBacktestInputTest extends TestCase
{
    public function test_it_adapts_validated_and_persisted_values_to_exact_backtest_input(): void
    {
        $input = ConfiguredPairBacktestInput::fromArray([
            'market_pair_id' => '12',
            'timeframe_type_id' => '4',
            'initial_capital' => '2500.50',
            'from' => '2026-10-10 09:00:00',
            'to' => '2026-10-11 17:00:00',
            'active_from' => '09:00',
            'active_until' => '17:00',
            'excluded_days' => ['6', '7'],
            'slippage_enabled' => '1',
            'slippage_pips' => '1.5',
            'slippage_pip_size' => '0.0001',
            'partial_fill_enabled' => true,
            'partial_fill_mode' => 'volume',
            'max_participation_rate' => '0.25',
            'volume_source' => 'traded_volume',
            'execution_volume_period' => 'candle',
            'unfilled_order_policy' => 'cancel',
            'include_cash_flows' => '1',
            'cpu_process_count' => '3',
            'use_fundamentals' => '0',
            'use_related_pairs' => '1',
        ]);

        $this->assertSame(12, $input->marketPairId);
        $this->assertSame(4, $input->timeframeTypeId);
        $this->assertSame(2500.5, $input->initialCapital);
        $this->assertInstanceOf(ActiveTradingSchedule::class, $input->activeSchedule);
        $this->assertInstanceOf(Vec::class, $input->excludedDays);
        $this->assertSame([6, 7], $input->excludedDays->toArray());
        $this->assertTrue($input->slippage->enabled);
        $this->assertSame(1.5, $input->slippage->pips);
        $this->assertSame(0.0001, $input->slippage->pipSize);
        $this->assertTrue($input->partialFill->enabled);
        $this->assertSame(PartialFillMode::Volume, $input->partialFill->mode);
        $this->assertSame(0.25, $input->partialFill->maxParticipationRate);
        $this->assertSame('traded_volume', $input->partialFill->volumeSource);
        $this->assertSame('candle', $input->partialFill->executionVolumePeriod);
        $this->assertSame(UnfilledOrderPolicy::Cancel, $input->partialFill->unfilledOrderPolicy);
        $this->assertTrue($input->includeCashFlows);
        $this->assertSame(3, $input->cpuProcessCount);
        $this->assertFalse($input->useFundamentals);
        $this->assertTrue($input->useRelatedPairs);
    }

    public function test_it_applies_execution_defaults_when_optional_configuration_is_absent(): void
    {
        $input = ConfiguredPairBacktestInput::fromArray([
            'market_pair_id' => 12,
            'timeframe_type_id' => 4,
            'initial_capital' => 1000,
            'from' => '2026-10-10 00:00:00',
            'to' => '2026-10-10 23:59:59',
            'active_from' => false,
            'active_until' => false,
        ]);

        $this->assertFalse($input->slippage->enabled);
        $this->assertSame(0.0, $input->slippage->pips);
        $this->assertNull($input->slippage->pipSize);
        $this->assertFalse($input->partialFill->enabled);
        $this->assertSame(PartialFillMode::Fixed, $input->partialFill->mode);
        $this->assertSame(1.0, $input->partialFill->ratio);
        $this->assertSame(UnfilledOrderPolicy::Keep, $input->partialFill->unfilledOrderPolicy);
        $this->assertFalse($input->includeCashFlows);
        $this->assertSame(1, $input->cpuProcessCount);
        $this->assertTrue($input->useFundamentals);
        $this->assertTrue($input->useRelatedPairs);
        $this->assertTrue($input->excludedDays->isEmpty());
    }

    public function test_it_rejects_persisted_portfolio_target_configuration(): void
    {
        $this->expectException(InvalidArgumentException::class);
        $this->expectExceptionMessage('Portfolio target mode is no longer supported.');

        ConfiguredPairBacktestInput::fromArray([
            'market_pair_id' => 12,
            'timeframe_type_id' => 4,
            'initial_capital' => 1000,
            'from' => '2026-10-10 00:00:00',
            'to' => '2026-10-10 23:59:59',
            'active_from' => false,
            'active_until' => false,
            'decision_mode' => 'portfolio_target',
        ]);
    }
}
