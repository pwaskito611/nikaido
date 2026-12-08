<?php

declare(strict_types=1);

namespace App\Platform\Native;

use App\Feature\Backtest\Config\SpecificPairTestConfig;
use App\Feature\Backtest\Data\BacktestExecutionConfiguration;
use App\Feature\MarketPairs\Data\InvalidCfdContractSpecification;
use App\Feature\MarketPairs\Data\NoMarketPriceData;
use Illuminate\Support\Facades\Log;
use InvalidArgumentException;
use RuntimeException;
use Symfony\Component\Process\Exception\ProcessStartFailedException;
use Symfony\Component\Process\Exception\ProcessTimedOutException;
use Symfony\Component\Process\Process;

class NativeEngine
{
    /**
     * Run a native evaluation operation with JSON input and output.
     *
     * @param  array<string, mixed>  $input
     * @return array<string, mixed>
     */
    public function evaluate(string $operation, array $input): array
    {
        $rustService = match ($operation) {
            'monte_carlo', 'persisted_pair_monte_carlo', 'persisted_overall_monte_carlo' => [
                'monte-carlo',
                'native.monte_carlo_service',
                'NIKAIDO_MONTE_CARLO_SERVICE',
                'Monte Carlo',
            ],
            'session_evaluation_page' => [
                'evaluation',
                'native.evaluation_service',
                'NIKAIDO_EVALUATION_SERVICE',
                'session evaluation',
            ],
            'performance_metrics' => [
                'performance-metrics',
                'native.performance_metrics_service',
                'NIKAIDO_PERFORMANCE_METRICS_SERVICE',
                'performance metrics',
            ],
            'persisted_pair_metrics' => [
                'persisted-pair-metrics',
                'native.persisted_pair_metrics_service',
                'NIKAIDO_PERSISTED_PAIR_METRICS_SERVICE',
                'persisted pair metrics',
            ],
            'persisted_spread_stress' => [
                'persisted-spread-stress',
                'native.persisted_spread_stress_service',
                'NIKAIDO_PERSISTED_SPREAD_STRESS_SERVICE',
                'persisted spread stress',
            ],
            'persisted_stress' => [
                'persisted-stress-metrics',
                'native.persisted_stress_metrics_service',
                'NIKAIDO_PERSISTED_STRESS_METRICS_SERVICE',
                'persisted stress metrics',
            ],
            'persisted_overall_evaluation' => [
                'persisted-overall-evaluation',
                'native.persisted_overall_evaluation_service',
                'NIKAIDO_PERSISTED_OVERALL_EVALUATION_SERVICE',
                'persisted overall evaluation',
            ],
            'evaluation_page' => [
                'persisted-evaluation-page',
                'native.persisted_evaluation_page_service',
                'NIKAIDO_PERSISTED_EVALUATION_PAGE_SERVICE',
                'persisted evaluation page',
            ],
            'persisted_evaluation_results' => [
                'persisted-evaluation-results',
                'native.persisted_evaluation_results_service',
                'NIKAIDO_PERSISTED_EVALUATION_RESULTS_SERVICE',
                'persisted evaluation results',
            ],
            default => throw new InvalidArgumentException(
                "Unsupported Rust evaluation operation: {$operation}.",
            ),
        };
        [$serviceName, $serviceConfig, $serviceEnvironment, $serviceLabel] = $rustService;

        $executionKey = 'ev_'.bin2hex(random_bytes(16));
        $configuration = [
            'schema_version' => 1,
            'execution_key' => $executionKey,
            'operation' => $operation,
            'input' => $input,
        ];
        if (! in_array($operation, [
            'performance_metrics',
            'monte_carlo',
            'session_evaluation_page',
            'persisted_spread_stress',
            'persisted_stress',
        ], true)) {
            $connectionName = config('database.default');
            $connection = config("database.connections.{$connectionName}");
            if (! is_array($connection) || ($connection['driver'] ?? null) !== 'mysql') {
                throw new RuntimeException('Native evaluation requires the configured MySQL connection.');
            }
            foreach (['host', 'username', 'password', 'database', 'port'] as $required) {
                if (! array_key_exists($required, $connection)) {
                    throw new RuntimeException("Resolved database connection is missing {$required}.");
                }
            }
            $configuration['database'] = [
                'host' => (string) $connection['host'],
                'username' => (string) $connection['username'],
                'password' => (string) $connection['password'],
                'database' => (string) $connection['database'],
                'port' => (int) $connection['port'],
            ];
        }
        $environment = [];
        $engine = config('native.control_plane');
        $service = config($serviceConfig);
        if (! is_string($engine) || $engine === '' || ! is_executable($engine)
            || ! is_string($service) || $service === ''
            || ! is_executable($service)) {
            throw new RuntimeException("The Rust control plane or {$serviceLabel} service is missing or not executable; run php artisan nikaido:build.");
        }
        $command = [$engine, $serviceName, '--key', $executionKey, '--config'];
        $environment[$serviceEnvironment] = $service;
        $directory = storage_path('framework/cache/native-engine');
        if (! is_dir($directory) && ! mkdir($directory, 0700, true) && ! is_dir($directory)) {
            throw new RuntimeException('The private native execution-config directory could not be created.');
        }
        $path = tempnam($directory, 'evaluation-');
        if ($path === false) {
            throw new RuntimeException('A private native evaluation-config file could not be created.');
        }

        try {
            $json = json_encode($configuration, JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION);
            if (file_put_contents($path, $json, LOCK_EX) !== strlen($json) || ! chmod($path, 0600)) {
                throw new RuntimeException('The native evaluation configuration could not be written securely.');
            }

            $process = new Process(
                array_merge($command, [$path]),
                base_path(),
                $environment,
            );
            $process->setTimeout(null);
            try {
                $exitCode = $process->run();
            } catch (ProcessStartFailedException|ProcessTimedOutException $exception) {
                throw new RuntimeException('The native evaluation process could not complete.', previous: $exception);
            }

            $response = json_decode($process->getOutput(), true);
            if (! is_array($response) || ($response['schema_version'] ?? null) !== 1
                || ($response['execution_key'] ?? null) !== $executionKey) {
                throw new RuntimeException(
                    'The evaluation service returned an invalid response contract.'
                    .$this->responseDiagnostic($process, $exitCode),
                );
            }
            if ($exitCode !== 0 || ($response['status'] ?? null) !== 'completed') {
                $code = $response['error']['code'] ?? 'engine_failure';
                $message = $response['error']['message'] ?? 'Native evaluation failed.';
                match ($code) {
                    'no_evaluation_results' => throw new NoPersistedEvaluationResults($message),
                    'no_closed_trades' => throw new NoClosedEvaluationTrades($message),
                    'invalid_evaluation_trade' => throw new InvalidPersistedEvaluationTrade($message),
                    'evaluation_workload_limit' => throw new EvaluationWorkloadLimitExceeded($message),
                    'no_observed_spread' => throw new NoObservedSpread($message),
                    'invalid_value' => throw new InvalidPersistedStressTestInput($message),
                    default => throw new RuntimeException("Native evaluation failed ({$code}): {$message}"),
                };
            }
            if (! is_array($response['result'] ?? null)) {
                throw new RuntimeException('The evaluation service omitted its result payload.');
            }

            $result = $response['result'];
            if (is_array($result['performance_metrics'] ?? null)) {
                if (($result['performance_metrics']['hasProfitFactor'] ?? false) === true
                    && ($result['performance_metrics']['profitFactor'] ?? null) === null) {
                    $result['performance_metrics']['profitFactor'] = INF;
                }
                unset($result['performance_metrics']['hasProfitFactor']);
            }
            if (($result['hasProfitFactor'] ?? false) === true
                && ($result['profitFactor'] ?? null) === null) {
                $result['profitFactor'] = INF;
            }
            unset($result['hasProfitFactor']);
            foreach (['baseline', 'scenario'] as $metricsKey) {
                if (($result[$metricsKey]['hasProfitFactor'] ?? false) === true
                    && ($result[$metricsKey]['values'][2] ?? null) === null) {
                    $result[$metricsKey]['values'][2] = INF;
                }
            }

            return $result;
        } finally {
            if (is_file($path) && ! unlink($path)) {
                throw new RuntimeException('The temporary native evaluation configuration could not be removed.');
            }
        }
    }

    /**
     * @return array{schema_version: int, execution_key: string, status: string, result: array<string, mixed>}
     */
    public function backtest(SpecificPairTestConfig $config, ?int $pairRunId = null): array
    {
        if ($config->marketPairId === null || $config->timeframeTypeId === null) {
            throw new RuntimeException('A market pair and timeframe are required for native execution.');
        }
        if ($pairRunId !== null && $pairRunId < 1) {
            throw new RuntimeException('Persisted native execution requires a positive pair-run ID.');
        }

        $executionKey = 'bt_'.bin2hex(random_bytes(16));
        $execution = new BacktestExecutionConfiguration(
            $config->slippage,
            $config->partialFill,
            $config->tradeCosts,
            $config->includeCashFlows,
        );
        $runtime = $this->runtimeConfiguration($config, $execution);
        $configuration = [
            'schema_version' => 1,
            'execution_key' => $executionKey,
            'market_pair_id' => $config->marketPairId,
            'timeframe_type_id' => $config->timeframeTypeId,
            'pair_run_id' => $pairRunId ?? 0,
            'base' => $config->base,
            'quote' => $config->quote,
            'from' => $config->from->format('Y-m-d H:i:s.u'),
            'to' => $config->to->format('Y-m-d H:i:s.u'),
            'execution_config_json' => json_encode(
                $execution->toArray(),
                JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION,
            ),
            'runtime' => $runtime,
        ];
        $connectionName = config('database.default');
        $connection = config("database.connections.{$connectionName}");
        if (! is_array($connection) || ($connection['driver'] ?? null) !== 'mysql') {
            throw new RuntimeException('Native backtests require the configured MySQL connection.');
        }
        foreach (['host', 'username', 'password', 'database', 'port'] as $required) {
            if (! array_key_exists($required, $connection)) {
                throw new RuntimeException("Resolved database connection is missing {$required}.");
            }
        }
        $configuration['database'] = [
            'host' => (string) $connection['host'],
            'username' => (string) $connection['username'],
            'password' => (string) $connection['password'],
            'database' => (string) $connection['database'],
            'port' => (int) $connection['port'],
        ];
        $controlPlane = config('native.control_plane');
        $backtestService = config('native.backtest_service');
        if (! is_string($controlPlane) || $controlPlane === '' || ! is_executable($controlPlane)
            || ! is_string($backtestService) || $backtestService === '' || ! is_executable($backtestService)) {
            throw new RuntimeException('The control plane or backtest service executable is missing or not executable. Run php artisan nikaido:build.');
        }

        $directory = storage_path('framework/cache/native-engine');
        if (! is_dir($directory) && ! mkdir($directory, 0700, true) && ! is_dir($directory)) {
            throw new RuntimeException('The private native execution-config directory could not be created.');
        }
        $path = tempnam($directory, 'job-');
        if ($path === false) {
            throw new RuntimeException('A private native execution-config file could not be created.');
        }

        try {
            $json = json_encode($configuration, JSON_THROW_ON_ERROR | JSON_PRESERVE_ZERO_FRACTION);
            if (file_put_contents($path, $json, LOCK_EX) !== strlen($json) || ! chmod($path, 0600)) {
                throw new RuntimeException('The native execution configuration could not be written securely.');
            }

            $process = new Process(
                [$controlPlane, 'backtest', '--key', $executionKey, '--config', $path],
                base_path(),
                ['NIKAIDO_BACKTEST_SERVICE' => $backtestService],
            );
            $process->setTimeout(300);
            try {
                $exitCode = $process->run();
            } catch (ProcessStartFailedException|ProcessTimedOutException $exception) {
                throw new RuntimeException('The control plane could not complete the backtest process.', previous: $exception);
            }

            $response = json_decode($process->getOutput(), true);
            if (! is_array($response) || ($response['schema_version'] ?? null) !== 1
                || ($response['execution_key'] ?? null) !== $executionKey) {
                throw new RuntimeException(
                    'The backtest service returned an invalid response contract.'
                    .$this->responseDiagnostic($process, $exitCode),
                );
            }
            if ($exitCode !== 0 || ($response['status'] ?? null) !== 'completed') {
                $code = $response['error']['code'] ?? 'engine_failure';
                $message = $response['error']['message'] ?? 'Native execution failed.';
                $diagnostic = trim($process->getErrorOutput());
                if ($diagnostic !== '') {
                    Log::error('Native backtest service failure diagnostics.', [
                        'pair_run_id' => $pairRunId,
                        'error_code' => $code,
                        'diagnostic' => substr($diagnostic, 0, 2000),
                    ]);
                }
                if ($code === 'invalid_contract') {
                    throw new InvalidCfdContractSpecification($message);
                }
                if ($code === 'no_market_data') {
                    throw new NoMarketPriceData($message);
                }

                throw new RuntimeException("Backtest service failed ({$code}): {$message}");
            }

            if (! is_array($response['result'] ?? null)) {
                throw new RuntimeException('The native engine omitted its result payload.');
            }

            return $response;
        } finally {
            if (is_file($path) && ! unlink($path)) {
                throw new RuntimeException('The temporary native execution configuration could not be removed.');
            }
        }
    }

    /**
     * @return array<string, mixed>
     */
    private function runtimeConfiguration(
        SpecificPairTestConfig $config,
        BacktestExecutionConfiguration $execution,
    ): array {
        $window = $config->activeSchedule->nativeWindowMinutes();
        $components = $execution->tradeCosts->components();
        $costs = [];
        foreach ($components as $name => $component) {
            $costs[$name] = $component->toArray();
        }

        return [
            'from_micros' => $this->timestampMicros($config->from),
            'to_micros' => $this->timestampMicros($config->to),
            'active_from_minute' => $window['from'],
            'active_until_minute' => $window['until'],
            'excluded_weekdays_mask' => array_reduce(
                $config->excludedDays->toArray(),
                static fn (int $mask, int $day): int => $mask | (1 << ($day - 1)),
                0,
            ),
            'initial_capital' => $config->initialCapital,
            'partial_fill_enabled' => $config->partialFill->enabled,
            'partial_fill_mode' => $config->partialFill->mode->value,
            'unfilled_order_policy' => $config->partialFill->unfilledOrderPolicy->value,
            'partial_fill_ratio' => $config->partialFill->ratio,
            'max_participation_rate' => $config->partialFill->maxParticipationRate,
            'slippage_enabled' => $config->slippage->enabled,
            'slippage_mode' => $config->slippage->mode->value,
            'slippage_direction' => $config->slippage->direction->value,
            'slippage_distribution' => $config->slippage->distribution->value,
            'pip_size' => $config->slippage->pipSize
                ?? (strtoupper($config->quote) === 'JPY' ? 0.01 : 0.0001),
            'fixed_slippage' => $config->slippage->fixedSlippage,
            'minimum_slippage' => $config->slippage->minimumSlippage,
            'maximum_slippage' => $config->slippage->maximumSlippage,
            'slippage_mean' => $config->slippage->mean,
            'slippage_standard_deviation' => $config->slippage->standardDeviation,
            'base_slippage' => $config->slippage->baseSlippage,
            'volatility_factor' => $config->slippage->volatilityFactor,
            'volume_impact_factor' => $config->slippage->volumeImpactFactor,
            'spread_factor' => $config->slippage->spreadFactor,
            'random_seed' => $config->slippage->randomSeed ?? random_int(1, 2_147_483_647),
            'trade_costs' => [
                'enabled' => $execution->tradeCosts->enabled,
                'components' => $costs,
            ],
            'include_cash_flows' => $execution->includeCashFlows,
            'cpu_process_count' => $config->cpuProcessCount,
            'use_fundamentals' => $config->useFundamentals,
            'use_related_pairs' => $config->useRelatedPairs,
        ];
    }

    private function timestampMicros(\DateTimeInterface $timestamp): int
    {
        return ((int) $timestamp->format('U') * 1_000_000) + (int) $timestamp->format('u');
    }

    private function responseDiagnostic(Process $process, int $exitCode): string
    {
        $stderr = trim($process->getErrorOutput());
        $stderr = $stderr === '' ? '<empty>' : substr($stderr, 0, 1000);

        return sprintf(
            ' (exit code %d; stdout %d bytes; stderr: %s)',
            $exitCode,
            strlen($process->getOutput()),
            $stderr,
        );
    }
}
