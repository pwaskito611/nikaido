#!/usr/bin/env php
<?php

declare(strict_types=1);

$service = $argv[1] ?? '';
$keyOption = $argv[2] ?? '';
$executionKey = $argv[3] ?? '';
$configOption = $argv[4] ?? '';
$configPath = $argv[5] ?? '';
$configuredService = getenv('NIKAIDO_MONTE_CARLO_SERVICE');
$configuration = is_file($configPath)
    ? json_decode((string) file_get_contents($configPath), true)
    : null;

if ($argc !== 6 || $service !== 'monte-carlo' || $keyOption !== '--key'
    || $configOption !== '--config' || ! is_file($configPath)
    || ! is_string($configuredService) || ! is_array($configuration)
    || ($configuration['schema_version'] ?? null) !== 1
    || ($configuration['execution_key'] ?? null) !== $executionKey
    || ($configuration['operation'] ?? null) !== 'persisted_overall_monte_carlo'
    || ($configuration['database']['host'] ?? null) !== '127.0.0.1'
    || ($configuration['database']['username'] ?? null) !== 'nikaido-test'
    || ($configuration['input']['run_id'] ?? null) !== 42
    || ($configuration['input']['pair_run_id'] ?? null) !== 0
    || ($configuration['input']['market_type_name'] ?? null) !== 'Forex') {
    fwrite(STDERR, "Invalid persisted overall Monte Carlo control-plane invocation.\n");
    exit(64);
}

fwrite(STDOUT, json_encode([
    'schema_version' => 1,
    'execution_key' => $executionKey,
    'status' => 'completed',
    'result' => [
        'equities' => [100.0, 110.0],
        'drawdowns' => [0.0, 10.0],
        'drawdownAmounts' => [0.0, 10.0],
        'tradesPerSimulation' => 2,
        'service' => $service,
        'configured_service' => $configuredService,
    ],
], JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION));
