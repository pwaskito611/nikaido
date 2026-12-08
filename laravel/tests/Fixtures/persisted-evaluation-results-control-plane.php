#!/usr/bin/env php
<?php

declare(strict_types=1);

$service = $argv[1] ?? '';
$keyOption = $argv[2] ?? '';
$executionKey = $argv[3] ?? '';
$configOption = $argv[4] ?? '';
$configPath = $argv[5] ?? '';
$configuredService = getenv('NIKAIDO_PERSISTED_EVALUATION_RESULTS_SERVICE');
$configuration = is_file($configPath)
    ? json_decode((string) file_get_contents($configPath), true)
    : null;

if ($argc !== 6 || $service !== 'persisted-evaluation-results' || $keyOption !== '--key'
    || $configOption !== '--config' || ! is_file($configPath)
    || ! is_string($configuredService) || ! is_array($configuration)
    || ($configuration['schema_version'] ?? null) !== 1
    || ($configuration['execution_key'] ?? null) !== $executionKey
    || ($configuration['operation'] ?? null) !== 'persisted_evaluation_results'
    || ($configuration['database']['host'] ?? null) !== '127.0.0.1'
    || ($configuration['database']['username'] ?? null) !== 'nikaido-test'
    || ($configuration['input']['run_id'] ?? null) !== 42
    || ($configuration['input']['pair_run_id'] ?? null) !== 43) {
    fwrite(STDERR, "Invalid persisted evaluation results control-plane invocation.\n");
    exit(64);
}

fwrite(STDOUT, json_encode([
    'schema_version' => 1,
    'execution_key' => $executionKey,
    'status' => 'completed',
    'result' => [
        'pair_runs' => [[
            'id' => 43,
            'pair_name' => 'EUR/USD',
            'result' => ['order_history' => [], 'results' => []],
        ]],
        'service' => $service,
        'configured_service' => $configuredService,
    ],
], JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION));
