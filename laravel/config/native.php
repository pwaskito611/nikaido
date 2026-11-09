<?php

declare(strict_types=1);

return [
    'compiler' => env('NIKAIDO_CXX_COMPILER', 'clang++-23'),
    'library' => env(
        'NIKAIDO_NATIVE_LIBRARY',
        base_path('native/output/libnikaido_backtest_engine.so'),
    ),
];
