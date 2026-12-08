<?php

declare(strict_types=1);

namespace App\Platform\Console\Commands;

use Illuminate\Console\Command;

class NikaidoSetupCommand extends Command
{
    protected $signature = 'nikaido:setup';

    protected $description = 'Prepare the database and build the Rust native CLI services';

    public function handle(): int
    {
        if (! $this->ensureEnvironmentFile() || ! $this->ensureSqliteDatabase()) {
            return self::FAILURE;
        }

        if (! is_string(config('app.key')) || config('app.key') === '') {
            if ($this->call('key:generate') !== self::SUCCESS) {
                return self::FAILURE;
            }
        }

        if ($this->call('nikaido:build') !== self::SUCCESS) {
            return self::FAILURE;
        }

        if ($this->call('migrate', ['--force' => true]) !== self::SUCCESS) {
            return self::FAILURE;
        }

        $this->info('Nikaido setup completed. The Rust native CLI services are ready.');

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
}
