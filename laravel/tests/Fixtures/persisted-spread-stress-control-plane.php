#!/usr/bin/env php
<?php

declare(strict_types=1);

$service = $argv[1] ?? '';
$keyOption = $argv[2] ?? '';
$executionKey = $argv[3] ?? '';
$configOption = $argv[4] ?? '';
$configPath = $argv[5] ?? '';
$configuredService = getenv('NIKAIDO_PERSISTED_SPREAD_STRESS_SERVICE');
$configuration = is_file($configPath)
    ? json_decode((string) file_get_contents($configPath), true)
    : null;

if ($argc !== 6 || $service !== 'persisted-spread-stress' || $keyOption !== '--key'
    || $configOption !== '--config' || ! is_file($configPath)
    || ! is_string($configuredService) || ! is_array($configuration)
    || ($configuration['schema_version'] ?? null) !== 1
    || ($configuration['execution_key'] ?? null) !== $executionKey
    || ($configuration['operation'] ?? null) !== 'persisted_spread_stress'
    || ($configuration['input']['result_json'] ?? null) !== '{"result":{"pair":"EUR/USD","results":[],"order_history":[]}}'
    || ($configuration['input']['addition_pips'] ?? null) !== 1.0
    || ($configuration['input']['synthetic'] ?? null) !== true
    || ($configuration['input']['output_capacity_limit'] ?? null) !== 4096
    || array_key_exists('database', $configuration)) {
    fwrite(STDERR, "Invalid persisted spread stress control-plane invocation.\n");
    exit(64);
}

fwrite(STDOUT, json_encode([
    'schema_version' => 1,
    'execution_key' => $executionKey,
    'status' => 'completed',
    'result' => [
        'addition_pips' => 1.0,
        'synthetic' => true,
        'trades_with_observed_spread' => 0,
        'additional_entry_cost' => 0.0,
        'additional_exit_cost' => 0.0,
        'baseline_net_profit_loss' => 0.0,
        'scenario_net_profit_loss' => 0.0,
        'stop_loss_touched_count' => 0,
        'stop_loss_triggered_by_spread_count' => 0,
        'trades' => [],
        'service' => $service,
        'configured_service' => $configuredService,
    ],
], JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION));
