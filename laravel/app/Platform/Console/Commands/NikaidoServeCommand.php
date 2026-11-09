<?php

declare(strict_types=1);

namespace App\Platform\Console\Commands;

use Illuminate\Foundation\Console\ServeCommand;

class NikaidoServeCommand extends ServeCommand
{
    protected function serverCommand()
    {
        $command = parent::serverCommand();

        array_splice($command, 1, 0, [
            '-d',
            'ffi.enable=preload',
            '-d',
            'opcache.enable_cli=1',
            '-d',
            'opcache.preload='.base_path('native/platform/ffi/preload.php'),
        ]);

        return $command;
    }
}
