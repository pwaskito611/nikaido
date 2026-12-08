#!/usr/bin/env php
<?php

declare(strict_types=1);

$service = $argv[1] ?? '';
$keyOption = $argv[2] ?? '';
$executionKey = $argv[3] ?? '';
$configOption = $argv[4] ?? '';
$configPath = $argv[5] ?? '';
$configuredService = getenv('NIKAIDO_PERSISTED_STRESS_METRICS_SERVICE');
$configuration = is_file($configPath)
    ? json_decode((string) file_get_contents($configPath), true)
    : null;
$result = is_array($configuration)
    ? json_decode($configuration['input']['result_json'] ?? '', true)
    : null;

if ($argc !== 6 || $service !== 'persisted-stress-metrics' || $keyOption !== '--key'
    || $configOption !== '--config' || ! is_file($configPath)
    || ! is_string($configuredService) || ! is_array($configuration)
    || ($configuration['schema_version'] ?? null) !== 1
    || ($configuration['execution_key'] ?? null) !== $executionKey
    || ($configuration['operation'] ?? null) !== 'persisted_stress'
    || ($configuration['input']['stress_parameter'] ?? null) !== 0.0
    || ($result['initial_capital'] ?? null) !== 1000.0
    || ($result['order_history'] ?? null) !== []
    || array_key_exists('database', $configuration)) {
    fwrite(STDERR, "Invalid persisted stress metrics control-plane invocation.\n");
    exit(64);
}

$metrics = array_fill(0, 25, 0.0);
fwrite(STDOUT, json_encode([
    'schema_version' => 1,
    'execution_key' => $executionKey,
    'status' => 'completed',
    'result' => [
        'baseline' => ['hasProfitFactor' => true, 'values' => $metrics],
        'scenario' => ['hasProfitFactor' => true, 'values' => $metrics],
        'service' => $service,
        'configured_service' => $configuredService,
    ],
], JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION));
