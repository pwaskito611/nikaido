<?php

declare(strict_types=1);

namespace Nikaido\Strategy\Enums;

enum IntrabarPhase: string
{
    case Open = 'open';
    case Low = 'low';
    case MidLow = 'mid_low';
    case Midpoint = 'midpoint';
    case MidHigh = 'mid_high';
    case High = 'high';
    case Close = 'close';
}
