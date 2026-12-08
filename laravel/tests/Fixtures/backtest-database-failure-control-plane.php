#!/usr/bin/env php
<?php

declare(strict_types=1);

$executionKey = $argv[3] ?? '';
$configPath = $argv[5] ?? '';
$configuration = is_file($configPath)
    ? json_decode((string) file_get_contents($configPath), true)
    : null;

if ($argc !== 6 || ($argv[1] ?? null) !== 'backtest' || ($argv[2] ?? null) !== '--key'
    || ($argv[4] ?? null) !== '--config' || ! is_array($configuration)
    || ($configuration['execution_key'] ?? null) !== $executionKey
    || ! is_string(getenv('NIKAIDO_BACKTEST_SERVICE'))) {
    fwrite(STDERR, "Invalid backtest control-plane invocation.\n");
    exit(64);
}

fwrite(STDERR, "Backtest database market-data query failed: fixture diagnostic.\n");
fwrite(STDOUT, json_encode([
    'schema_version' => 1,
    'execution_key' => $executionKey,
    'status' => 'failed',
    'error' => [
        'code' => 'database_failure',
        'message' => 'The backtest database operation failed.',
    ],
], JSON_THROW_ON_ERROR));
exit(1);
