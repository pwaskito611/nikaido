#!/usr/bin/env php
<?php

declare(strict_types=1);

$service = $argv[1] ?? '';
$keyOption = $argv[2] ?? '';
$executionKey = $argv[3] ?? '';
$configOption = $argv[4] ?? '';
$configPath = $argv[5] ?? '';
$configuredService = getenv('NIKAIDO_PERSISTED_OVERALL_EVALUATION_SERVICE');
$configuration = is_file($configPath)
    ? json_decode((string) file_get_contents($configPath), true)
    : null;

if ($argc !== 6 || $service !== 'persisted-overall-evaluation' || $keyOption !== '--key'
    || $configOption !== '--config' || ! is_file($configPath)
    || ! is_string($configuredService) || ! is_array($configuration)
    || ($configuration['schema_version'] ?? null) !== 1
    || ($configuration['execution_key'] ?? null) !== $executionKey
    || ($configuration['operation'] ?? null) !== 'persisted_overall_evaluation'
    || ($configuration['input']['run_id'] ?? null) !== 42
    || ($configuration['input']['include_decisions'] ?? null) !== false
    || ($configuration['database']['host'] ?? null) !== '127.0.0.1') {
    fwrite(STDERR, "Invalid persisted overall evaluation control-plane invocation.\n");
    exit(64);
}

fwrite(STDOUT, json_encode([
    'schema_version' => 1,
    'execution_key' => $executionKey,
    'status' => 'completed',
    'result' => [
        'result' => [
            'pair' => 'Overall · Forex',
            'initial_capital' => 1000.0,
            'results' => [],
            'order_history' => [],
        ],
        'successful_pair_count' => 2,
        'performance_metrics' => [
            'hasProfitFactor' => true,
            'profitFactor' => null,
            'closedTradeCount' => 4,
            'averageDrawdownPercent' => 2.0,
            'maximumDrawdownPercent' => 4.0,
            'medianDrawdownPercent' => 2.0,
        ],
        'service' => $service,
        'configured_service' => $configuredService,
    ],
], JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION));
