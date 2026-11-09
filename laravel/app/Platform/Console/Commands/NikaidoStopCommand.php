<?php

declare(strict_types=1);

namespace App\Platform\Console\Commands;

use App\Platform\Console\NikaidoProcessManager;
use Illuminate\Console\Command;
use RuntimeException;

class NikaidoStopCommand extends Command
{
    protected $signature = 'nikaido:stop';

    protected $description = 'Stop Nikaido servers and queue workers, then cancel pending jobs';

    public function handle(NikaidoProcessManager $processes): int
    {
        try {
            $stopped = $processes->stopAll();
        } catch (RuntimeException $exception) {
            $this->error($exception->getMessage());

            return self::FAILURE;
        }

        $this->line($stopped['server'] ? 'Server stopped.' : 'Server was not running.');
        $this->line($stopped['worker'] ? 'Queue workers stopped.' : 'No project queue workers were running.');
        $this->info("Cancelled {$stopped['deleted_jobs']} pending queued job(s). Failed-job history was preserved.");

        return self::SUCCESS;
    }
}
