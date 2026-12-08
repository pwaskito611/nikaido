<?php

declare(strict_types=1);

$rustSuffix = PHP_OS_FAMILY === 'Windows' ? '.exe' : '';

return [
    'control_plane' => env(
        'NIKAIDO_CONTROL_PLANE',
        base_path('native/control-plane/target/release/control-plane'.$rustSuffix),
    ),
    'backtest_service' => env(
        'NIKAIDO_BACKTEST_SERVICE',
        base_path('native/modules/backtest/backtest/target/release/backtest-database'.$rustSuffix),
    ),
    'monte_carlo_service' => env(
        'NIKAIDO_MONTE_CARLO_SERVICE',
        base_path('native/modules/evaluation/monte-carlo/target/release/monte-carlo'.$rustSuffix),
    ),
    'evaluation_service' => env(
        'NIKAIDO_EVALUATION_SERVICE',
        base_path('native/modules/evaluation/session-evaluation-page/target/release/session-evaluation-page'.$rustSuffix),
    ),
    'performance_metrics_service' => env(
        'NIKAIDO_PERFORMANCE_METRICS_SERVICE',
        base_path('native/modules/evaluation/performance-metrics/target/release/performance-metrics'.$rustSuffix),
    ),
    'persisted_pair_metrics_service' => env(
        'NIKAIDO_PERSISTED_PAIR_METRICS_SERVICE',
        base_path('native/modules/evaluation/persisted-pair-metrics/target/release/persisted-pair-metrics'.$rustSuffix),
    ),
    'persisted_spread_stress_service' => env(
        'NIKAIDO_PERSISTED_SPREAD_STRESS_SERVICE',
        base_path('native/modules/evaluation/persisted-spread-stress/target/release/persisted-spread-stress'.$rustSuffix),
    ),
    'persisted_stress_metrics_service' => env(
        'NIKAIDO_PERSISTED_STRESS_METRICS_SERVICE',
        base_path('native/modules/evaluation/persisted-stress-metrics/target/release/persisted-stress-metrics'.$rustSuffix),
    ),
    'persisted_overall_evaluation_service' => env(
        'NIKAIDO_PERSISTED_OVERALL_EVALUATION_SERVICE',
        base_path('native/modules/evaluation/persisted-overall-evaluation/target/release/persisted-overall-evaluation'.$rustSuffix),
    ),
    'persisted_evaluation_page_service' => env(
        'NIKAIDO_PERSISTED_EVALUATION_PAGE_SERVICE',
        base_path('native/modules/evaluation/persisted-evaluation-page/target/release/persisted-evaluation-page'.$rustSuffix),
    ),
    'persisted_evaluation_results_service' => env(
        'NIKAIDO_PERSISTED_EVALUATION_RESULTS_SERVICE',
        base_path('native/modules/evaluation/persisted-evaluation-results/target/release/persisted-evaluation-results'.$rustSuffix),
    ),
];
