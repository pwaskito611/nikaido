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
    || ($configuration['operation'] ?? null) !== 'monte_carlo'
    || ($configuration['input']['simulation_count'] ?? null) !== 8
    || ($configuration['input']['random_seed'] ?? null) !== 43) {
    fwrite(STDERR, "Invalid Monte Carlo control-plane invocation.\n");
    exit(64);
}

fwrite(STDOUT, json_encode([
    'schema_version' => 1,
    'execution_key' => $executionKey,
    'status' => 'completed',
    'result' => [
        'equities' => array_fill(0, 8, 105.0),
        'drawdowns' => array_fill(0, 8, 0.0),
        'drawdownAmounts' => array_fill(0, 8, 0.0),
        'service' => $service,
        'configured_service' => $configuredService,
    ],
], JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION));
