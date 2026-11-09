<?php

declare(strict_types=1);

namespace App\Platform\Console\Commands;

use App\Platform\Native\NativeKernel;
use FFI\Exception;
use Illuminate\Console\Command;
use Symfony\Component\Process\Exception\ProcessStartFailedException;
use Symfony\Component\Process\Exception\ProcessTimedOutException;
use Symfony\Component\Process\Process;

class NikaidoSetupCommand extends Command
{
    protected $signature = 'nikaido:setup';

    protected $description = 'Prepare the database and build the required native C++ backtest kernels';

    public function handle(NativeKernel $native): int
    {
        if (! extension_loaded('FFI')) {
            $this->error('The PHP FFI extension is required. Enable it for the PHP CLI and run this command again.');

            return self::FAILURE;
        }

        if (! $this->ensureEnvironmentFile() || ! $this->ensureSqliteDatabase()) {
            return self::FAILURE;
        }

        if (! is_string(config('app.key')) || config('app.key') === '') {
            if ($this->call('key:generate') !== self::SUCCESS) {
                return self::FAILURE;
            }
        }

        $nativeDirectory = base_path('native');
        $nativeLibrary = config('native.library');
        if (! is_string($nativeLibrary) || $nativeLibrary === '') {
            $this->error('The native library path must be a non-empty string.');

            return self::FAILURE;
        }
        $nativeCompiler = config('native.compiler');
        if (! is_string($nativeCompiler) || $nativeCompiler === '') {
            $this->error('The native C++ compiler must be a non-empty command.');

            return self::FAILURE;
        }
        $nativeBuildDirectory = "{$nativeDirectory}/build-clang23";

        if (! $this->runBuildProcess(
            [
                'cmake',
                '-S',
                $nativeDirectory,
                '-B',
                $nativeBuildDirectory,
                '-DCMAKE_BUILD_TYPE=Release',
                "-DCMAKE_CXX_COMPILER={$nativeCompiler}",
                "-DNIKAIDO_FFI_LIBRARY={$nativeLibrary}",
            ],
            'Configuring native C++ kernels',
        ) || ! $this->runBuildProcess(
            ['cmake', '--build', $nativeBuildDirectory, '--parallel'],
            'Compiling native C++ kernels',
        ) || ! $this->runBuildProcess(
            ['ctest', '--test-dir', $nativeBuildDirectory, '--output-on-failure'],
            'Testing native C++ kernels',
        )) {
            return self::FAILURE;
        }

        try {
            $native->assertAvailable();
        } catch (Exception|\RuntimeException $exception) {
            $this->error("The native library could not be loaded: {$exception->getMessage()}");

            return self::FAILURE;
        }

        if ($this->call('migrate', ['--force' => true]) !== self::SUCCESS) {
            return self::FAILURE;
        }

        $this->info('Nikaido setup completed. Native C++ kernels are ready.');
        $this->comment('The local `php artisan serve` command enables FFI preload automatically.');
        $this->comment('For PHP-FPM, configure these system-level directives and restart FPM:');
        $this->line('ffi.enable=preload');
        $this->line('opcache.preload='.base_path('native/platform/ffi/preload.php'));
        $this->comment('If FPM runs as root, also set opcache.preload_user to its pool user.');

        return self::SUCCESS;
    }

    private function ensureEnvironmentFile(): bool
    {
        $environmentFile = base_path('.env');
        if (is_file($environmentFile)) {
            return true;
        }

        if (! copy(base_path('.env.example'), $environmentFile)) {
            $this->error('Could not create the root .env file from .env.example.');

            return false;
        }

        $this->info('Created the root .env file from .env.example.');

        return true;
    }

    private function ensureSqliteDatabase(): bool
    {
        if (config('database.default') !== 'sqlite') {
            return true;
        }

        $database = config('database.connections.sqlite.database');
        if (! is_string($database) || $database === ':memory:' || str_starts_with($database, 'file:')) {
            return true;
        }

        $directory = dirname($database);
        if (! is_dir($directory) && ! mkdir($directory, 0775, true) && ! is_dir($directory)) {
            $this->error("Could not create the SQLite database directory: {$directory}");

            return false;
        }

        if (! is_file($database) && ! touch($database)) {
            $this->error("Could not create the SQLite database file: {$database}");

            return false;
        }

        return true;
    }

    /**
     * @param  list<string>  $command
     */
    private function runBuildProcess(array $command, string $description): bool
    {
        $this->comment("{$description}...");
        $process = new Process($command, base_path());
        $process->setTimeout(300);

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
