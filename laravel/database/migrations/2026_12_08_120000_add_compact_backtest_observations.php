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
        Schema::table('market_type_backtest_pair_summary', function (Blueprint $table): void {
            $table->unsignedBigInteger('evaluated_candle_count')->default(0);
        });

        Schema::table('market_type_backtest_order_history', function (Blueprint $table): void {
            $table->decimal('entry_spread', 30, 12)->nullable();
            $table->decimal('minimum_spread', 30, 12)->nullable();
            $table->decimal('maximum_spread', 30, 12)->nullable();
            $table->boolean('has_observed_spread')->nullable();
        });

        DB::table('market_type_backtest_pair_summary')->update([
            'evaluated_candle_count' => DB::raw(
                '(SELECT COUNT(DISTINCT decision.candle_id) '.
                'FROM market_type_backtest_decision AS decision '.
                'WHERE decision.pair_run_id = market_type_backtest_pair_summary.pair_run_id)',
            ),
        ]);
    }

    public function down(): void
    {
        Schema::table('market_type_backtest_order_history', function (Blueprint $table): void {
            $table->dropColumn([
                'entry_spread',
                'minimum_spread',
                'maximum_spread',
                'has_observed_spread',
            ]);
        });

        Schema::table('market_type_backtest_pair_summary', function (Blueprint $table): void {
            $table->dropColumn('evaluated_candle_count');
        });
    }
};
