<?php

declare(strict_types=1);

use Illuminate\Database\Migrations\Migration;
use Illuminate\Database\Schema\Blueprint;
use Illuminate\Support\Facades\DB;
use Illuminate\Support\Facades\Schema;

return new class extends Migration
{
    public function up(): void
    {
        Schema::table('market_type_backtest_run', function (Blueprint $table): void {
            $table->unsignedBigInteger('market_type_id')->nullable()->change();
        });
    }

    public function down(): void
    {
        if (DB::table('market_type_backtest_run')->whereNull('market_type_id')->exists()) {
            throw new RuntimeException('Cannot roll back while All Categories backtest runs exist.');
        }

        Schema::table('market_type_backtest_run', function (Blueprint $table): void {
            $table->unsignedBigInteger('market_type_id')->nullable(false)->change();
        });
    }
};
