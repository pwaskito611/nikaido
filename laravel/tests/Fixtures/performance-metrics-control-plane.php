#!/usr/bin/env php
<?php

declare(strict_types=1);

$service = $argv[1] ?? '';
$keyOption = $argv[2] ?? '';
$executionKey = $argv[3] ?? '';
$configOption = $argv[4] ?? '';
$configPath = $argv[5] ?? '';
$configuredService = getenv('NIKAIDO_PERFORMANCE_METRICS_SERVICE');
$configuration = is_file($configPath)
    ? json_decode((string) file_get_contents($configPath), true)
    : null;

if ($argc !== 6 || $service !== 'performance-metrics' || $keyOption !== '--key'
    || $configOption !== '--config' || ! is_file($configPath)
    || ! is_string($configuredService) || ! is_array($configuration)
    || ($configuration['schema_version'] ?? null) !== 1
    || ($configuration['execution_key'] ?? null) !== $executionKey
    || ($configuration['operation'] ?? null) !== 'performance_metrics'
    || isset($configuration['database'])
    || ($configuration['input']['initial_capital'] ?? null) !== 100.0
    || count($configuration['input']['trades'] ?? []) !== 1
    || count($configuration['input']['movements'] ?? []) !== 1) {
    fwrite(STDERR, "Invalid performance metrics control-plane invocation.\n");
    exit(64);
}

fwrite(STDOUT, json_encode([
    'schema_version' => 1,
    'execution_key' => $executionKey,
    'status' => 'completed',
    'result' => [
        'hasProfitFactor' => true,
        'profitFactor' => null,
        'closedTradeCount' => 1,
        'averageDrawdownPercent' => 0.0,
        'maximumDrawdownPercent' => 0.0,
        'medianDrawdownPercent' => 0.0,
        'service' => $service,
        'configured_service' => $configuredService,
    ],
], JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION));
