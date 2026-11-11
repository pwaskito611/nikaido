<?php

declare(strict_types=1);

$nativeExtension = match (PHP_OS_FAMILY) {
    'Windows' => '.dll',
    'Darwin' => '.dylib',
    default => '.so',
};
$engineSuffix = PHP_OS_FAMILY === 'Windows' ? '.exe' : '';

return [
    'compiler' => env('NIKAIDO_CXX_COMPILER', 'clang++-23'),
    'engine' => env(
        'NIKAIDO_NATIVE_ENGINE',
        base_path('native/output/nikaido-engine'.$engineSuffix),
    ),
    'library' => env(
        'NIKAIDO_NATIVE_LIBRARY',
        base_path('native/output/'.(PHP_OS_FAMILY === 'Windows' ? '' : 'lib').'nikaido_backtest_engine'.$nativeExtension),
    ),
    'strategy_library' => env(
        'NIKAIDO_STRATEGY_LIBRARY',
        base_path('native/output/'.(PHP_OS_FAMILY === 'Windows' ? '' : 'lib').'nikaido_strategy_builtin'.$nativeExtension),
    ),
];
