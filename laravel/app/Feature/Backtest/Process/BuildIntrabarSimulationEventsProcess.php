<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Process;

use App\Feature\Backtest\Data\IntrabarSimulationEvent;
use App\Feature\MarketPrice\Model\MarketPrice;
use App\Platform\Native\NativeKernel;
use DateTimeImmutable;
use Exact\Collection\Vec;
use Generator;
use Nikaido\Strategy\Enums\IntrabarPhase;
use Nikaido\Strategy\Models\IntrabarPricePoint;
use Nikaido\Strategy\Models\StrategyMarketEvent;

class BuildIntrabarSimulationEventsProcess
{
    private const NATIVE_CANDLE_BATCH_SIZE = 2048;

    public function __construct(
        private readonly ?NativeKernel $native = null,
    ) {}

    /**
     * @param  Vec<MarketPrice>  $candles
     * @return Generator<int, IntrabarSimulationEvent>
     */
    public function execute(Vec $candles): Generator
    {
        yield from $this->executeNative($candles);
    }

    /**
     * @param  Vec<MarketPrice>  $candles
     * @return Generator<int, IntrabarSimulationEvent>
     */
    private function executeNative(Vec $candles): Generator
    {
        $native = $this->native ?? new NativeKernel;
        $previousCandles = Vec::empty();
        $phases = IntrabarPhase::cases();
        $candleCount = $candles->count();

        for ($offset = 0; $offset < $candleCount; $offset += self::NATIVE_CANDLE_BATCH_SIZE) {
            $batch = $candles->slice($offset, self::NATIVE_CANDLE_BATCH_SIZE);
            $points = $native->buildIntrabar($batch);
            $pointIndex = 0;

            foreach ($batch as $candle) {
                for ($phaseIndex = 0; $phaseIndex < count($phases); $phaseIndex++) {
                    $point = $points[$pointIndex++];
                    $strategyPoint = new IntrabarPricePoint(
                        DateTimeImmutable::createFromInterface($candle->price_date),
                        $phases[$point->phase],
                        (float) $point->mid,
                        $this->nullableNumber((float) $point->bid),
                        $this->nullableNumber((float) $point->ask),
                        $this->nullableNumber((float) $point->volume),
                        $this->nullableNumber((float) $point->cumulative_volume),
                        $candle->volume_type,
                    );
                    $strategyEvent = new StrategyMarketEvent($previousCandles, $strategyPoint);
                    $executionCandle = $this->executionCandle(
                        $candle,
                        $strategyPoint,
                        (float) $point->source_high,
                        (float) $point->source_low,
                    );

                    yield new IntrabarSimulationEvent($candle, $executionCandle, $strategyEvent);
                }

                $previousCandles = $previousCandles->append($candle);
            }
        }
    }

    private function nullableNumber(float $value): ?float
    {
        return is_finite($value) ? $value : null;
    }

    private function executionCandle(
        MarketPrice $source,
        IntrabarPricePoint $point,
        float $sourceHigh,
        float $sourceLow,
    ): MarketPrice {
        $attributes = array_replace($source->getAttributes(), [
            'open' => $point->mid,
            'high' => $point->mid,
            'low' => $point->mid,
            'close' => $point->mid,
            'mid_low' => $point->mid,
            'midpoint' => $point->mid,
            'mid_high' => $point->mid,
            'source_high' => $sourceHigh,
            'source_low' => $sourceLow,
            'bid_open' => $point->bid,
            'bid_high' => $point->bid,
            'bid_low' => $point->bid,
            'bid_close' => $point->bid,
            'bid_mid_low' => $point->bid,
            'bid_midpoint' => $point->bid,
            'bid_mid_high' => $point->bid,
            'ask_open' => $point->ask,
            'ask_high' => $point->ask,
            'ask_low' => $point->ask,
            'ask_close' => $point->ask,
            'ask_mid_low' => $point->ask,
            'ask_midpoint' => $point->ask,
            'ask_mid_high' => $point->ask,
            'volume' => $point->volume,
            'intrabar_phase' => $point->phase->value,
        ]);
        $candle = new MarketPrice;
        $candle->setRawAttributes($attributes, true);

        return $candle;
    }
}
