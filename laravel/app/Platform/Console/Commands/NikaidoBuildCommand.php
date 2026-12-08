<?php

declare(strict_types=1);

namespace App\Platform\Console\Commands;

use Illuminate\Console\Command;
use Symfony\Component\Process\Exception\ProcessStartFailedException;
use Symfony\Component\Process\Exception\ProcessTimedOutException;
use Symfony\Component\Process\Process;

final class NikaidoBuildCommand extends Command
{
    protected $signature = 'nikaido:build';

    protected $description = 'Build and test the Rust native CLI services';

    public function handle(): int
    {
        $controlPlane = config('native.control_plane');
        $backtestService = config('native.backtest_service');
        $monteCarloService = config('native.monte_carlo_service');
        $evaluationService = config('native.evaluation_service');
        $performanceMetricsService = config('native.performance_metrics_service');
        $persistedPairMetricsService = config('native.persisted_pair_metrics_service');
        $persistedSpreadStressService = config('native.persisted_spread_stress_service');
        $persistedStressMetricsService = config('native.persisted_stress_metrics_service');
        $persistedOverallEvaluationService = config('native.persisted_overall_evaluation_service');
        $persistedEvaluationPageService = config('native.persisted_evaluation_page_service');
        $persistedEvaluationResultsService = config('native.persisted_evaluation_results_service');
        if (! is_string($controlPlane) || $controlPlane === ''
            || ! is_string($backtestService) || $backtestService === ''
            || ! is_string($monteCarloService) || $monteCarloService === ''
            || ! is_string($evaluationService) || $evaluationService === ''
            || ! is_string($performanceMetricsService) || $performanceMetricsService === ''
            || ! is_string($persistedPairMetricsService) || $persistedPairMetricsService === ''
            || ! is_string($persistedSpreadStressService) || $persistedSpreadStressService === ''
            || ! is_string($persistedStressMetricsService) || $persistedStressMetricsService === ''
            || ! is_string($persistedOverallEvaluationService) || $persistedOverallEvaluationService === ''
            || ! is_string($persistedEvaluationPageService) || $persistedEvaluationPageService === ''
            || ! is_string($persistedEvaluationResultsService) || $persistedEvaluationResultsService === '') {
            $this->error('Control-plane, backtest-service, Monte Carlo, evaluation-service, performance-metrics-service, persisted-pair-metrics-service, persisted-spread-stress-service, persisted-stress-metrics-service, persisted-overall-evaluation-service, persisted-evaluation-page-service, and persisted-evaluation-results-service paths must be configured.');

            return self::FAILURE;
        }
        $controlPlaneProject = base_path('native/control-plane');
        $backtestProject = base_path('native/modules/backtest/backtest');
        $strategyProject = base_path('src');
        $monteCarloProject = base_path('native/modules/evaluation/monte-carlo');
        $evaluationProject = base_path('native/modules/evaluation/session-evaluation-page');
        $performanceMetricsProject = base_path('native/modules/evaluation/performance-metrics');
        $persistedPairMetricsProject = base_path('native/modules/evaluation/persisted-pair-metrics');
        $persistedSpreadStressProject = base_path('native/modules/evaluation/persisted-spread-stress');
        $persistedStressMetricsProject = base_path('native/modules/evaluation/persisted-stress-metrics');
        $persistedOverallEvaluationProject = base_path('native/modules/evaluation/persisted-overall-evaluation');
        $persistedEvaluationPageProject = base_path('native/modules/evaluation/persisted-evaluation-page');
        $persistedEvaluationResultsProject = base_path('native/modules/evaluation/persisted-evaluation-results');
        foreach ([
            "{$strategyProject}/Cargo.toml",
            "{$strategyProject}/rust-toolchain.toml",
            "{$controlPlaneProject}/Cargo.toml",
            "{$controlPlaneProject}/rust-toolchain.toml",
            "{$backtestProject}/Cargo.toml",
            "{$monteCarloProject}/Cargo.toml",
            "{$monteCarloProject}/rust-toolchain.toml",
            "{$evaluationProject}/Cargo.toml",
            "{$evaluationProject}/rust-toolchain.toml",
            "{$performanceMetricsProject}/Cargo.toml",
            "{$performanceMetricsProject}/rust-toolchain.toml",
            "{$persistedPairMetricsProject}/Cargo.toml",
            "{$persistedPairMetricsProject}/rust-toolchain.toml",
            "{$persistedSpreadStressProject}/Cargo.toml",
            "{$persistedSpreadStressProject}/rust-toolchain.toml",
            "{$persistedStressMetricsProject}/Cargo.toml",
            "{$persistedStressMetricsProject}/rust-toolchain.toml",
            "{$persistedOverallEvaluationProject}/Cargo.toml",
            "{$persistedOverallEvaluationProject}/rust-toolchain.toml",
            "{$persistedEvaluationPageProject}/Cargo.toml",
            "{$persistedEvaluationPageProject}/rust-toolchain.toml",
            "{$persistedEvaluationResultsProject}/Cargo.toml",
            "{$persistedEvaluationResultsProject}/rust-toolchain.toml",
        ] as $requiredSource) {
            if (! is_file($requiredSource)) {
                $this->error("Required Rust project source is missing: {$requiredSource}");

                return self::FAILURE;
            }
        }
        if (! $this->runProcess(
            ['cargo', 'test', '--all-targets'],
            'Testing Rust strategy library',
            $strategyProject,
        )
            || ! $this->runProcess(
                ['cargo', 'build', '--release'],
                'Building Rust strategy library',
                $strategyProject,
            )
            || ! $this->runProcess(
                ['cargo', 'test', '--all-targets'],
                'Testing Rust control plane',
                $controlPlaneProject,
            )
            || ! $this->runProcess(
                ['cargo', 'build', '--release'],
                'Building Rust control plane',
                $controlPlaneProject,
            )
            || ! $this->runProcess(
                ['cargo', 'test', '--all-targets'],
                'Testing Rust backtest service',
                $backtestProject,
            )
            || ! $this->runProcess(
                ['cargo', 'build', '--release'],
                'Building Rust backtest service',
                $backtestProject,
            )
            || ! $this->runProcess(
                ['cargo', 'test', '--all-targets'],
                'Testing Rust Monte Carlo service',
                $monteCarloProject,
            )
            || ! $this->runProcess(
                ['cargo', 'build', '--release'],
                'Building Rust Monte Carlo service',
                $monteCarloProject,
            )
            || ! $this->runProcess(
                ['cargo', 'test', '--all-targets'],
                'Testing Rust session evaluation service',
                $evaluationProject,
            )
            || ! $this->runProcess(
                ['cargo', 'build', '--release'],
                'Building Rust session evaluation service',
                $evaluationProject,
            )
            || ! $this->runProcess(
                ['cargo', 'test', '--all-targets'],
                'Testing Rust performance metrics service',
                $performanceMetricsProject,
            )
            || ! $this->runProcess(
                ['cargo', 'build', '--release'],
                'Building Rust performance metrics service',
                $performanceMetricsProject,
            )
            || ! $this->runProcess(
                ['cargo', 'test', '--all-targets'],
                'Testing Rust persisted pair metrics service',
                $persistedPairMetricsProject,
            )
            || ! $this->runProcess(
                ['cargo', 'build', '--release'],
                'Building Rust persisted pair metrics service',
                $persistedPairMetricsProject,
            )
            || ! $this->runProcess(
                ['cargo', 'test', '--all-targets'],
                'Testing Rust persisted spread stress service',
                $persistedSpreadStressProject,
            )
            || ! $this->runProcess(
                ['cargo', 'build', '--release'],
                'Building Rust persisted spread stress service',
                $persistedSpreadStressProject,
            )
            || ! $this->runProcess(
                ['cargo', 'test', '--all-targets'],
                'Testing Rust persisted stress metrics service',
                $persistedStressMetricsProject,
            )
            || ! $this->runProcess(
                ['cargo', 'build', '--release'],
                'Building Rust persisted stress metrics service',
                $persistedStressMetricsProject,
            )
            || ! $this->runProcess(
                ['cargo', 'test', '--all-targets'],
                'Testing Rust persisted overall evaluation service',
                $persistedOverallEvaluationProject,
            )
            || ! $this->runProcess(
                ['cargo', 'build', '--release'],
                'Building Rust persisted overall evaluation service',
                $persistedOverallEvaluationProject,
            )
            || ! $this->runProcess(
                ['cargo', 'test', '--all-targets'],
                'Testing Rust persisted evaluation page service',
                $persistedEvaluationPageProject,
            )
            || ! $this->runProcess(
                ['cargo', 'build', '--release'],
                'Building Rust persisted evaluation page service',
                $persistedEvaluationPageProject,
            )
            || ! $this->runProcess(
                ['cargo', 'test', '--all-targets'],
                'Testing Rust persisted evaluation results service',
                $persistedEvaluationResultsProject,
            )
            || ! $this->runProcess(
                ['cargo', 'build', '--release'],
                'Building Rust persisted evaluation results service',
                $persistedEvaluationResultsProject,
            )) {
            return self::FAILURE;
        }

        $rustSuffix = PHP_OS_FAMILY === 'Windows' ? '.exe' : '';
        if (! $this->copyConfiguredExecutable(
            "{$controlPlaneProject}/target/release/control-plane{$rustSuffix}",
            $controlPlane,
        ) || ! $this->copyConfiguredExecutable(
            "{$backtestProject}/target/release/backtest-database{$rustSuffix}",
            $backtestService,
        ) || ! $this->copyConfiguredExecutable(
            "{$monteCarloProject}/target/release/monte-carlo{$rustSuffix}",
            $monteCarloService,
        ) || ! $this->copyConfiguredExecutable(
            "{$evaluationProject}/target/release/session-evaluation-page{$rustSuffix}",
            $evaluationService,
        ) || ! $this->copyConfiguredExecutable(
            "{$performanceMetricsProject}/target/release/performance-metrics{$rustSuffix}",
            $performanceMetricsService,
        ) || ! $this->copyConfiguredExecutable(
            "{$persistedPairMetricsProject}/target/release/persisted-pair-metrics{$rustSuffix}",
            $persistedPairMetricsService,
        ) || ! $this->copyConfiguredExecutable(
            "{$persistedSpreadStressProject}/target/release/persisted-spread-stress{$rustSuffix}",
            $persistedSpreadStressService,
        ) || ! $this->copyConfiguredExecutable(
            "{$persistedStressMetricsProject}/target/release/persisted-stress-metrics{$rustSuffix}",
            $persistedStressMetricsService,
        ) || ! $this->copyConfiguredExecutable(
            "{$persistedOverallEvaluationProject}/target/release/persisted-overall-evaluation{$rustSuffix}",
            $persistedOverallEvaluationService,
        ) || ! $this->copyConfiguredExecutable(
            "{$persistedEvaluationPageProject}/target/release/persisted-evaluation-page{$rustSuffix}",
            $persistedEvaluationPageService,
        ) || ! $this->copyConfiguredExecutable(
            "{$persistedEvaluationResultsProject}/target/release/persisted-evaluation-results{$rustSuffix}",
            $persistedEvaluationResultsService,
        )) {
            return self::FAILURE;
        }

        if (! is_executable($controlPlane) || ! is_executable($backtestService)
            || ! is_executable($monteCarloService)
            || ! is_executable($evaluationService) || ! is_executable($performanceMetricsService)
            || ! is_executable($persistedPairMetricsService) || ! is_executable($persistedSpreadStressService)
            || ! is_executable($persistedStressMetricsService) || ! is_executable($persistedOverallEvaluationService)
            || ! is_executable($persistedEvaluationPageService) || ! is_executable($persistedEvaluationResultsService)) {
            $this->error('Build completed without producing one or more configured native services.');

            return self::FAILURE;
        }

        $this->info('Rust strategy library, control-plane, backtest, Monte Carlo, session evaluation, performance metrics, persisted pair metrics, persisted spread stress, persisted stress metrics, persisted overall evaluation, persisted evaluation page, and persisted evaluation results services are built and tested.');

        return self::SUCCESS;
    }

    /**
     * @param  list<string>  $command
     */
    private function runProcess(array $command, string $description, ?string $workingDirectory = null): bool
    {
        $this->comment("{$description}...");
        $process = new Process($command, $workingDirectory ?? base_path());
        $process->setTimeout(600);
        try {
            $exitCode = $process->run(fn (string $type, string $buffer) => $this->output->write($buffer));
        } catch (ProcessStartFailedException|ProcessTimedOutException $exception) {
            $this->error("{$description} failed: {$exception->getMessage()}");

            return false;
        }
        if ($exitCode !== self::SUCCESS) {
            $this->error("{$description} failed with exit code {$exitCode}.");

            return false;
        }

        return true;
    }

    private function copyConfiguredExecutable(string $builtPath, string $configuredPath): bool
    {
        $builtRealPath = realpath($builtPath);
        $configuredRealPath = realpath($configuredPath);
        if ($builtRealPath !== false && $builtRealPath === $configuredRealPath) {
            return true;
        }
        if (! is_file($builtPath)) {
            $this->error("Rust build output is missing: {$builtPath}");

            return false;
        }

        $directory = dirname($configuredPath);
        if (! is_dir($directory) && ! mkdir($directory, 0755, true) && ! is_dir($directory)) {
            $this->error("Could not create executable directory: {$directory}");

            return false;
        }
        if (! copy($builtPath, $configuredPath)) {
            $this->error("Could not install executable at the configured path: {$configuredPath}");

            return false;
        }
        if (PHP_OS_FAMILY !== 'Windows' && ! chmod($configuredPath, 0755)) {
            $this->error("Could not mark the configured executable as executable: {$configuredPath}");

            return false;
        }

        return is_executable($configuredPath);
    }
}
