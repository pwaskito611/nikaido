<?php

declare(strict_types=1);

namespace App\Platform\Console\Commands;

use Illuminate\Console\Command;
use Symfony\Component\Process\Process;
use Throwable;

class NikaidoWorkerSupervisorCommand extends Command
{
    protected $signature = 'nikaido:worker-supervisor';

    protected $description = 'Keep the Nikaido queue worker running';

    public function handle(): int
    {
        if (! function_exists('pcntl_async_signals') || ! function_exists('pcntl_signal')) {
            $this->error('The Nikaido queue worker supervisor requires the PHP PCNTL extension.');

            return self::FAILURE;
        }

        $stopping = false;
        $worker = null;
        $shutdown = static function (int $signal) use (&$stopping, &$worker): void {
            $stopping = true;
            if ($worker instanceof Process && $worker->isRunning()) {
                $worker->signal($signal);
            }
        };

        pcntl_async_signals(true);
        pcntl_signal(SIGTERM, $shutdown);
        pcntl_signal(SIGINT, $shutdown);

        while (! $stopping) {
            $worker = new Process(
                [PHP_BINARY, base_path('artisan'), 'queue:work', '--tries=1', '--timeout=0', '--max-jobs=1'],
                base_path(),
            );
            $worker->setTimeout(null);

            try {
                $exitCode = $worker->run(static function (string $type, string $buffer): void {
                    fwrite($type === Process::ERR ? STDERR : STDOUT, $buffer);
                });
            } catch (Throwable $exception) {
                $this->error($exception->getMessage());
                $exitCode = self::FAILURE;
            }

            $worker = null;
            if ($stopping) {
                break;
            }

            if ($exitCode !== self::SUCCESS) {
                $this->warn("Queue worker exited with code {$exitCode}; restarting in 1 second.");
                usleep(1_000_000);
            }
        }

        return self::SUCCESS;
    }
}
