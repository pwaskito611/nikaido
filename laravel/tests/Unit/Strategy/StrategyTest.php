<?php

declare(strict_types=1);

namespace Tests\Unit\Strategy;

use App\Platform\Strategy\Strategy;
use DateTimeImmutable;
use Exact\Collection\Vec;
use Nikaido\Strategy\Enums\IntrabarPhase;
use Nikaido\Strategy\Enums\StrategySignal;
use Nikaido\Strategy\Models\IntrabarPricePoint;
use Nikaido\Strategy\Models\StrategyDecision;
use Nikaido\Strategy\Models\StrategyExecutionContext;
use Nikaido\Strategy\Models\StrategyMarketEvent;
use Tests\TestCase;

class StrategyTest extends TestCase
{
    public function test_native_strategy_adapter_tracks_strategy_state_for_basic_events(): void
    {
        $candles = $this->marketEvents([$this->candle(100.0), $this->candle(101.0)]);
        $context = new StrategyExecutionContext(10000.0, 'units', 1.0);
        $generator = (new Strategy)->execute($candles, $context);
        $actual = iterator_to_array($generator, false);

        $this->assertCount(2 * count(IntrabarPhase::cases()), $actual);
        $this->assertContainsOnlyInstancesOf(StrategyDecision::class, $actual);
        $this->assertSame([100.0, 101.0], $generator->getReturn()['completedCloses']);
        $this->assertTrue($generator->getReturn()['historyInitialized']);
    }

    public function test_it_emits_long_after_bullish_ema_cross_above_sma_200_with_two_to_one_reward(): void
    {
        $candles = array_map(
            fn (float $close, int $index): object => $this->candle($close, $index === 200 ? [
                'bid_low' => 129.0,
                'low' => 129.0,
            ] : []),
            [...array_map(static fn (int $index): float => 120 - $index * 0.1, range(0, 199)), 130.0, 130.0],
            array_keys([...range(0, 199), 200, 201]),
        );

        $decisions = $this->decisions($candles);
        $entryEvent = $this->eventIndex(201, IntrabarPhase::Open);

        foreach (array_slice(IntrabarPhase::cases(), 0, -1) as $phase) {
            $this->assertSame(StrategySignal::None, $decisions->at($this->eventIndex(200, $phase))->signal);
        }
        $this->assertSame(StrategySignal::Long, $decisions->at($entryEvent)->signal);
        $this->assertSame(129.0, $decisions->at($entryEvent)->stopLoss);
        $this->assertSame(132.0, $decisions->at($entryEvent)->takeProfit);
        $this->assertSame(100.0, $decisions->at($entryEvent)->quantity);
        foreach (array_slice(IntrabarPhase::cases(), 1) as $phase) {
            $this->assertSame(StrategySignal::None, $decisions->at($this->eventIndex(201, $phase))->signal);
        }
    }

    public function test_a_repeated_close_timestamp_does_not_clear_the_pending_open_signal(): void
    {
        $closes = [...array_map(static fn (int $index): float => 120 - $index * 0.1, range(0, 199)), 130.0, 130.0];
        $candles = array_map(
            fn (float $close, int $index): object => $this->candle($close, $index === 200
                ? ['bid_low' => 129.0, 'low' => 129.0]
                : []),
            $closes,
            array_keys($closes),
        );
        $events = $this->marketEvents($candles);
        $closeEventIndex = $this->eventIndex(200, IntrabarPhase::Close);
        array_splice($events, $closeEventIndex + 1, 0, [$events[$closeEventIndex]]);

        [$decisions] = $this->runStrategy($events, new StrategyExecutionContext(10000.0, 'units', 1.0));

        $this->assertSame(StrategySignal::None, $decisions[$closeEventIndex + 1]->signal);
        $this->assertSame(
            StrategySignal::Long,
            $decisions[$this->eventIndex(201, IntrabarPhase::Open) + 1]->signal,
        );
    }

    public function test_native_adapter_returns_a_decision_and_state_for_a_single_current_event(): void
    {
        $candles = [...array_fill(0, 200, $this->candle(100.0)), $this->candle(130.0)];
        $events = $this->marketEvents($candles);
        $context = new StrategyExecutionContext(10000.0, 'units', 1.0);
        $generator = (new Strategy)->execute([$events[0]], $context);
        $decisions = iterator_to_array($generator, false);

        $this->assertSame(StrategySignal::None, $decisions[0]->signal);
        $this->assertIsArray($generator->getReturn());
    }

    public function test_it_accepts_and_returns_state_for_the_next_calculation(): void
    {
        $context = new StrategyExecutionContext(10000.0, 'units', 1.0);
        $events = $this->marketEvents([$this->candle(100.0), $this->candle(101.0)]);
        [, $state] = $this->runStrategy(array_slice($events, 0, count(IntrabarPhase::cases())), $context);
        [$expected] = $this->runStrategy(
            array_slice($events, count(IntrabarPhase::cases())),
            $context,
            $state,
        );
        $generator = (new Strategy)->execute(
            array_slice($events, count(IntrabarPhase::cases())),
            $context,
            $state,
        );
        $actual = iterator_to_array($generator, false);

        $this->assertSame([100.0], $state['completedCloses']);
        $this->assertEquals($expected, $actual);
        $this->assertSame([100.0, 101.0], $generator->getReturn()['completedCloses']);
    }

    public function test_it_emits_short_after_bearish_ema_cross_below_sma_200_with_two_to_one_reward(): void
    {
        $closes = [...array_map(static fn (int $index): float => 80 + $index * 0.1, range(0, 199)), 70.0];
        $candles = array_map(
            fn (float $close, int $index): object => $this->candle($close, $index === 200 ? [
                'ask_high' => 71.0,
                'high' => 71.0,
            ] : []),
            [...$closes, 70.0],
            array_keys([...$closes, 201]),
        );

        $decisions = $this->decisions($candles);
        $entryEvent = $this->eventIndex(201, IntrabarPhase::Open);

        $this->assertSame(StrategySignal::Short, $decisions->at($entryEvent)->signal);
        $this->assertSame(71.0, $decisions->at($entryEvent)->stopLoss);
        $this->assertSame(68.0, $decisions->at($entryEvent)->takeProfit);
    }

    public function test_it_falls_back_to_low_when_bid_low_is_unavailable(): void
    {
        $closes = [...array_map(static fn (int $index): float => 120 - $index * 0.1, range(0, 199)), 130.0];
        $candles = array_map(
            fn (float $close, int $index): object => $this->candle($close, $index === 200 ? [
                'bid_low' => null,
                'low' => 128.0,
            ] : []),
            [...$closes, 130.0],
            array_keys([...$closes, 201]),
        );

        $decisions = $this->decisions($candles);

        $entryEvent = $this->eventIndex(201, IntrabarPhase::Open);
        $this->assertSame(StrategySignal::Long, $decisions->at($entryEvent)->signal);
        $this->assertSame(128.0, $decisions->at($entryEvent)->stopLoss);
    }

    public function test_it_falls_back_to_high_when_ask_high_is_unavailable(): void
    {
        $closes = [...array_map(static fn (int $index): float => 80 + $index * 0.1, range(0, 199)), 70.0];
        $candles = array_map(
            fn (float $close, int $index): object => $this->candle($close, $index === 200 ? [
                'ask_high' => null,
                'high' => 72.0,
            ] : []),
            [...$closes, 70.0],
            array_keys([...$closes, 201]),
        );

        $decisions = $this->decisions($candles);

        $entryEvent = $this->eventIndex(201, IntrabarPhase::Open);
        $this->assertSame(StrategySignal::Short, $decisions->at($entryEvent)->signal);
        $this->assertSame(72.0, $decisions->at($entryEvent)->stopLoss);
    }

    public function test_it_returns_no_signal_before_200_candles_are_available(): void
    {
        $candles = array_map(fn (): object => $this->candle(100.0), range(1, 199));

        $decisions = $this->decisions($candles);

        $this->assertCount(199 * count(IntrabarPhase::cases()), $decisions);
        $this->assertSame(StrategySignal::None, $decisions->last()->signal);
    }

    public function test_it_rejects_a_bullish_cross_when_price_is_below_the_sma_200(): void
    {
        $closes = [...array_fill(0, 100, 150.0), ...array_fill(0, 100, 100.0), 115.0];
        $candles = array_map(
            fn (float $close): object => $this->candle($close),
            $closes,
        );

        $decisions = $this->decisions($candles);

        $this->assertSame(StrategySignal::None, $decisions->last()->signal);
    }

    public function test_it_sizes_entries_to_one_percent_of_the_current_capital(): void
    {
        $closes = [
            ...array_map(static fn (int $index): float => 120 - $index * 0.1, range(0, 199)),
            130.0,
            90.0,
            140.0,
            140.0,
        ];
        $candles = $this->marketEvents(array_map(
            function (float $close, int $index): object {
                $attributes = match ($index) {
                    200 => ['bid_low' => 129.0, 'low' => 129.0],
                    201 => ['open' => 130.0, 'high' => 131.0, 'ask_open' => 130.0, 'bid_open' => 130.0],
                    202 => ['bid_low' => 139.0, 'low' => 139.0],
                    default => [],
                };

                return $this->candle($close, $attributes);
            },
            $closes,
            array_keys($closes),
        ));
        $context = new StrategyExecutionContext(10000.0, 'units', 1.0);
        $firstQuantity = null;
        $secondQuantity = null;
        $firstEntryEvent = $this->eventIndex(201, IntrabarPhase::Open);
        $secondEntryEvent = $this->eventIndex(203, IntrabarPhase::Open);

        foreach ((new Strategy)->execute($candles, $context) as $index => $decision) {
            if ($index === $firstEntryEvent) {
                $this->assertSame(StrategySignal::Long, $decision->signal);
                $firstQuantity = $decision->quantity;
                $context->currentCapital = 20000.0;
            }

            if ($index === $secondEntryEvent) {
                $this->assertSame(StrategySignal::Long, $decision->signal);
                $secondQuantity = $decision->quantity;
            }
        }

        $this->assertEqualsWithDelta(100.0, $firstQuantity, 0.000001);
        $this->assertEqualsWithDelta(200.0, $secondQuantity, 0.000001);
    }

    public function test_it_accounts_for_contract_multiplier_when_sizing_risk(): void
    {
        $closes = [...array_map(static fn (int $index): float => 120 - $index * 0.1, range(0, 199)), 130.0, 130.0];
        $candles = $this->marketEvents(array_map(
            fn (float $close, int $index): object => $this->candle($close, $index === 200
                ? ['bid_low' => 129.0, 'low' => 129.0]
                : []),
            $closes,
            array_keys($closes),
        ));
        $context = new StrategyExecutionContext(10000.0, 'contract', 50.0);
        $entryEvent = $this->eventIndex(201, IntrabarPhase::Open);

        foreach ((new Strategy)->execute($candles, $context) as $index => $decision) {
            if ($index === $entryEvent) {
                $this->assertSame(StrategySignal::Long, $decision->signal);
                $this->assertSame(2.0, $decision->quantity);
                $this->assertSame(
                    100.0,
                    $decision->quantity * abs($candles[$index]->current->ask - $decision->stopLoss) * 50,
                );
            }
        }
    }

    public function test_it_sizes_lots_from_the_risk_budget_and_price_distance(): void
    {
        $closes = [...array_map(static fn (int $index): float => 120 - $index * 0.1, range(0, 199)), 130.0, 130.0];
        $candles = $this->marketEvents(array_map(
            fn (float $close, int $index): object => $this->candle($close, $index === 200 ? [
                'bid_low' => 129.0,
                'low' => 129.0,
            ] : []),
            $closes,
            array_keys($closes),
        ));
        $context = new StrategyExecutionContext(10000.0, 'lot', 100000.0);
        $entryEvent = $this->eventIndex(201, IntrabarPhase::Open);

        foreach ((new Strategy)->execute($candles, $context) as $index => $decision) {
            if ($index === $entryEvent) {
                $this->assertSame(StrategySignal::Long, $decision->signal);
                $this->assertSame(0.001, $decision->quantity);
                $this->assertSame(
                    100.0,
                    $decision->quantity * abs($candles[$index]->current->ask - $decision->stopLoss) * 100000,
                );
            }
        }
    }

    public function test_it_skips_entries_when_current_capital_cannot_fund_a_positive_position(): void
    {
        $closes = [...array_map(static fn (int $index): float => 120 - $index * 0.1, range(0, 199)), 130.0, 130.0];
        $candles = $this->marketEvents(array_map(
            fn (float $close, int $index): object => $this->candle($close, $index === 200
                ? ['bid_low' => 129.0, 'low' => 129.0]
                : []),
            $closes,
            array_keys($closes),
        ));
        $context = new StrategyExecutionContext(10000.0, 'units', 1.0);
        $context->currentCapital = -1.0;
        $entryEvent = $this->eventIndex(201, IntrabarPhase::Open);

        foreach ((new Strategy)->execute($candles, $context) as $index => $decision) {
            if ($index === $entryEvent) {
                $this->assertSame(StrategySignal::None, $decision->signal);
                $this->assertNull($decision->quantity);
            }
        }
    }

    private function candle(float $close, array $quotes = []): object
    {
        return (object) [
            'close' => $close,
            'open' => $close,
            'high' => $close + 1,
            'low' => $close - 1,
            'ask_open' => $close,
            'ask_high' => $close + 1,
            'ask_low' => $close - 1,
            'ask_close' => $close,
            'bid_open' => $close,
            'bid_high' => $close + 1,
            'bid_low' => $close - 1,
            'bid_close' => $close,
            ...$quotes,
        ];
    }

    /**
     * @param  iterable<object>  $candles
     * @return Vec<StrategyDecision>
     */
    private function decisions(iterable $candles, float $capital = 10000.0): Vec
    {
        return Vec::fromArray(iterator_to_array(
            (new Strategy)->execute(
                $this->marketEvents($candles),
                new StrategyExecutionContext($capital, 'units', 1.0),
            ),
            false,
        ));
    }

    /**
     * @param  iterable<StrategyMarketEvent>  $events
     * @param  array<string, mixed>|null  $state
     * @return array{list<StrategyDecision>, array<string, mixed>}
     */
    private function runStrategy(iterable $events, StrategyExecutionContext $context, ?array $state = null): array
    {
        $generator = (new Strategy)->execute($events, $context, $state);
        $decisions = iterator_to_array($generator, false);

        return [$decisions, $generator->getReturn()];
    }

    /**
     * @param  list<object>  $candles
     * @return list<StrategyMarketEvent>
     */
    private function marketEvents(array $candles): array
    {
        $events = [];
        $previousCandles = Vec::empty();
        foreach ($candles as $index => $candle) {
            $open = (float) $candle->open;
            $high = (float) $candle->high;
            $low = (float) $candle->low;
            $close = (float) $candle->close;
            $midpoint = ($low + $high) / 2;
            $midLow = ($low + $midpoint) / 2;
            $midHigh = ($midpoint + $high) / 2;
            $prices = [
                IntrabarPhase::Open->value => $open,
                IntrabarPhase::Low->value => $low,
                IntrabarPhase::MidLow->value => $midLow,
                IntrabarPhase::Midpoint->value => $midpoint,
                IntrabarPhase::MidHigh->value => $midHigh,
                IntrabarPhase::High->value => $high,
                IntrabarPhase::Close->value => $close,
            ];

            foreach (IntrabarPhase::cases() as $phase) {
                $bid = $this->quoteAt($candle, 'bid', $phase);
                $ask = $this->quoteAt($candle, 'ask', $phase);
                $mid = $bid !== null && $ask !== null ? ($bid + $ask) / 2 : $prices[$phase->value];
                $events[] = new StrategyMarketEvent(
                    $previousCandles,
                    new IntrabarPricePoint(
                        new DateTimeImmutable('@'.($index + 1)),
                        $phase,
                        $mid,
                        $bid,
                        $ask,
                        null,
                        null,
                        null,
                    ),
                );
            }

            $previousCandles = $previousCandles->append($candle);
        }

        return $events;
    }

    private function eventIndex(int $candleIndex, IntrabarPhase $phase): int
    {
        return $candleIndex * count(IntrabarPhase::cases())
            + array_search($phase, IntrabarPhase::cases(), true);
    }

    private function quoteAt(object $candle, string $side, IntrabarPhase $phase): ?float
    {
        if (in_array($phase, [IntrabarPhase::MidLow, IntrabarPhase::Midpoint, IntrabarPhase::MidHigh], true)) {
            $low = $candle->{$side.'_low'};
            $high = $candle->{$side.'_high'};
            if (! is_numeric($low) || ! is_numeric($high)) {
                return null;
            }
            $midpoint = ((float) $low + (float) $high) / 2;

            return match ($phase) {
                IntrabarPhase::MidLow => ((float) $low + $midpoint) / 2,
                IntrabarPhase::Midpoint => $midpoint,
                IntrabarPhase::MidHigh => ($midpoint + (float) $high) / 2,
                default => null,
            };
        }

        $suffix = match ($phase) {
            IntrabarPhase::Open => 'open',
            IntrabarPhase::Low => 'low',
            IntrabarPhase::High => 'high',
            IntrabarPhase::Close => 'close',
            default => null,
        };
        if ($suffix === null) {
            return null;
        }
        $value = $candle->{$side.'_'.$suffix};

        return is_numeric($value) ? (float) $value : null;
    }
}
