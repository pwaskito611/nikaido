<?php

declare(strict_types=1);

use App\Platform\Console\Commands\NikaidoBuildCommand;
use App\Platform\Console\Commands\NikaidoSetupCommand;
use App\Platform\Console\Commands\NikaidoStartCommand;
use App\Platform\Console\Commands\NikaidoStopCommand;
use App\Platform\Console\Commands\NikaidoWorkerSupervisorCommand;
use App\Platform\Infrastructure\NikaidoLaravelApplication;
use Illuminate\Foundation\Configuration\Middleware;

$projectRoot = dirname(__DIR__, 2);

$app = NikaidoLaravelApplication::configure(basePath: $projectRoot)
    ->withRouting(
        web: __DIR__.'/../routes/web.php',
        api: [
            $projectRoot.'/laravel/app/Feature/Backtest/api.php',
            $projectRoot.'/laravel/app/Feature/DataImport/api.php',
            $projectRoot.'/laravel/app/Feature/Fundamentals/api.php',
            $projectRoot.'/laravel/app/Feature/CashFlows/api.php',
            $projectRoot.'/laravel/app/Feature/News/api.php',
            $projectRoot.'/laravel/app/Feature/MarketExploration/api.php',
        ],
        commands: __DIR__.'/../routes/console.php',
        health: '/up',
    )
    ->withCommands([
        NikaidoBuildCommand::class,
        NikaidoStartCommand::class,
        NikaidoSetupCommand::class,
        NikaidoStopCommand::class,
        NikaidoWorkerSupervisorCommand::class,
    ])
    ->withMiddleware(function (Middleware $middleware): void {
        //
    })
    ->withExceptions()
    ->create();

return $app;
