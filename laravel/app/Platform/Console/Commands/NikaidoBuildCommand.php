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

    protected $description = 'Build and test the standalone Nikaido native engine';

    public function handle(): int
    {
        $nativeDirectory = base_path('native');
        $buildDirectory = "{$nativeDirectory}/build-clang23";
        $compiler = config('native.compiler');
        $library = config('native.library');
        $engine = config('native.engine');
        $strategyLibrary = config('native.strategy_library');
        if (! is_string($compiler) || $compiler === ''
            || ! is_string($library) || $library === ''
            || ! is_string($engine) || $engine === ''
            || ! is_string($strategyLibrary) || $strategyLibrary === '') {
            $this->error('Native compiler, engine, library, and strategy paths must be configured.');

            return self::FAILURE;
        }
        foreach ([
            "{$nativeDirectory}/CMakeLists.txt",
            "{$nativeDirectory}/engine/main.cpp",
            "{$nativeDirectory}/modules/backtest/Process/BacktestRuntime.cpp",
        ] as $requiredSource) {
            if (! is_file($requiredSource)) {
                $this->error("Required native source is missing: {$requiredSource}");

                return self::FAILURE;
            }
        }

        $configure = [
            'cmake',
            '-S', $nativeDirectory,
            '-B', $buildDirectory,
            '-DCMAKE_BUILD_TYPE=Release',
            "-DCMAKE_CXX_COMPILER={$compiler}",
            '-DNIKAIDO_ENGINE_OUTPUT_DIRECTORY='.dirname($engine),
            '-DNIKAIDO_STRATEGY_OUTPUT_DIRECTORY='.dirname($strategyLibrary),
        ];
        if (! $this->runProcess($configure, 'Configuring native engine')
            || ! $this->runProcess(
                ['cmake', '--build', $buildDirectory, '--parallel', '2'],
                'Building native engine',
            )
            || ! $this->runProcess(
                ['ctest', '--test-dir', $buildDirectory, '--output-on-failure'],
                'Testing native engine',
            )) {
            return self::FAILURE;
        }

        if (! is_executable($engine) || ! is_file($library) || ! is_file($strategyLibrary)) {
            $this->error('Native build completed without producing the configured engine, shared library, and strategy plugin.');

            return self::FAILURE;
        }

        $this->info('Native engine and shared library are built and tested.');

        return self::SUCCESS;
    }

    /**
     * @param  list<string>  $command
     */
    private function runProcess(array $command, string $description): bool
    {
        $this->comment("{$description}...");
        $process = new Process($command, base_path());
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
}
