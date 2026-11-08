<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Data;

use Exact\Type\Option\Option;
use UnexpectedValueException;

enum StressTestPriceSource: string
{
    case Open = 'open';
    case Close = 'close';
    case Low = 'low';
    case High = 'high';
    case MidLow = 'mid_low';
    case Midpoint = 'midpoint';
    case MidHigh = 'mid_high';
    case BidOpen = 'bid_open';
    case BidClose = 'bid_close';
    case BidMidLow = 'bid_mid_low';
    case BidMidpoint = 'bid_midpoint';
    case BidMidHigh = 'bid_mid_high';
    case AskOpen = 'ask_open';
    case AskClose = 'ask_close';
    case AskMidLow = 'ask_mid_low';
    case AskMidpoint = 'ask_midpoint';
    case AskMidHigh = 'ask_mid_high';
    case BidLow = 'bid_low';
    case AskHigh = 'ask_high';
    case BidHigh = 'bid_high';
    case AskLow = 'ask_low';

    /** @return Option<self> */
    public static function fromPersistedValue(mixed $value, string $field): Option
    {
        if ($value === null) {
            return Option::none();
        }
        if (! is_string($value) || self::tryFrom($value) === null) {
            throw new UnexpectedValueException("Stress-test order {$field} is unsupported.");
        }

        return Option::some(self::from($value));
    }
}
