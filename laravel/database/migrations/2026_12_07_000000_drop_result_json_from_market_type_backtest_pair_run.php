<?php

declare(strict_types=1);

use Illuminate\Database\Migrations\Migration;
use Illuminate\Database\Schema\Blueprint;
use Illuminate\Support\Facades\Schema;

return new class extends Migration
{
    public function up(): void
    {
        if (! Schema::hasColumn('market_type_backtest_pair_run', 'result')) {
            return;
        }

        Schema::table('market_type_backtest_pair_run', function (Blueprint $table): void {
            $table->dropColumn('result');
        });
    }

    public function down(): void
    {
        if (Schema::hasColumn('market_type_backtest_pair_run', 'result')) {
            return;
        }

        Schema::table('market_type_backtest_pair_run', function (Blueprint $table): void {
            $table->json('result')->nullable();
        });
    }
};
