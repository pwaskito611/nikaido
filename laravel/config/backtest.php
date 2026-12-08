<?php

declare(strict_types=1);

return [
    'cpu_process_count' => (int) env('NIKAIDO_BACKTEST_CPU_PROCESS_COUNT', 1),
    'use_fundamentals' => filter_var(
        env('NIKAIDO_BACKTEST_USE_FUNDAMENTALS', false),
        FILTER_VALIDATE_BOOLEAN,
    ),
    'use_related_pairs' => filter_var(
        env('NIKAIDO_BACKTEST_USE_RELATED_PAIRS', false),
        FILTER_VALIDATE_BOOLEAN,
    ),
];
