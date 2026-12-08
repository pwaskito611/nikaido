<?php

declare(strict_types=1);

use Illuminate\Database\Migrations\Migration;
use Illuminate\Database\Schema\Blueprint;
use Illuminate\Support\Facades\DB;
use Illuminate\Support\Facades\Schema;

return new class extends Migration
{
    private const TABLES = [
        'market_type_backtest_pair_summary',
        'market_type_backtest_order_history',
        'market_type_backtest_order_fill',
        'market_type_backtest_order_observation',
        'market_type_backtest_trade_cost',
        'market_type_backtest_decision',
        'market_type_backtest_cash_flow',
    ];

    public function up(): void
    {
        $this->removeEmptyPartialTables();

        Schema::create('market_type_backtest_pair_summary', function (Blueprint $table): void {
            $table->unsignedBigInteger('pair_run_id')->primary();
            $table->decimal('initial_capital', 30, 12);
            $table->decimal('ending_capital', 30, 12);
            $table->decimal('gross_realized_profit_loss', 30, 12);
            $table->decimal('realized_profit_loss', 30, 12);
            $table->decimal('total_trade_costs', 30, 12);
            $table->decimal('cash_flow_total', 30, 12);
            $table->string('timeframe', 32);
            $table->dateTime('result_from');
            $table->dateTime('result_to');
            $table->string('quantity_unit', 16);
            $table->decimal('units_per_lot', 30, 12);
            $table->decimal('quantity_multiplier', 30, 12);
            $table->timestamps();
            $table->foreign('pair_run_id', 'mtb_pair_summary_pair_run_fk')
                ->references('id')
                ->on('market_type_backtest_pair_run')
                ->cascadeOnDelete();
        });

        Schema::create('market_type_backtest_order_history', function (Blueprint $table): void {
            $table->id();
            $table->unsignedBigInteger('pair_run_id');
            $table->unsignedBigInteger('order_key');
            $table->string('signal', 16);
            $table->dateTime('open_date');
            $table->dateTime('close_date')->nullable();
            $table->decimal('entry_price', 30, 12);
            $table->string('entry_price_source', 32);
            $table->decimal('stop_loss', 30, 12)->nullable();
            $table->decimal('take_profit', 30, 12)->nullable();
            $table->string('close_reason', 64)->nullable();
            $table->decimal('close_price', 30, 12)->nullable();
            $table->decimal('strategy_quantity', 30, 12);
            $table->string('quantity_unit', 16);
            $table->decimal('quantity_multiplier', 30, 12);
            $table->decimal('pnl_multiplier', 30, 12);
            $table->decimal('risk_amount', 30, 12);
            $table->decimal('requested_risk_amount', 30, 12);
            $table->decimal('position_size', 30, 12);
            $table->decimal('requested_position_size', 30, 12);
            $table->decimal('remaining_entry_quantity', 30, 12);
            $table->decimal('remaining_position_size', 30, 12);
            $table->decimal('closed_position_size', 30, 12);
            $table->decimal('cancelled_entry_quantity', 30, 12);
            $table->decimal('cancelled_exit_quantity', 30, 12);
            $table->decimal('realized_profit_loss', 30, 12);
            $table->decimal('gross_realized_profit_loss', 30, 12)->nullable();
            $table->decimal('capital_at_open', 30, 12);
            $table->decimal('profit_loss', 30, 12)->nullable();
            $table->decimal('capital_after_close', 30, 12)->nullable();
            $table->decimal('requested_initial_margin', 30, 12)->nullable();
            $table->string('entry_order_type', 16)->nullable();
            $table->string('entry_status', 24)->nullable();
            $table->string('exit_status', 24)->nullable();
            $table->decimal('requested_entry_price', 30, 12)->nullable();
            $table->dateTime('decision_date')->nullable();
            $table->boolean('portfolio_entry_rejected')->default(false);
            $table->decimal('portfolio_allocation_factor', 30, 12)->nullable();
            $table->decimal('portfolio_requested_risk_amount', 30, 12)->nullable();
            $table->decimal('portfolio_allocated_risk_amount', 30, 12)->nullable();
            $table->string('portfolio_rejection_reason', 64)->nullable();
            $table->timestamps();
            $table->unique(['pair_run_id', 'order_key'], 'mtb_order_identity');
            $table->index(['pair_run_id', 'open_date', 'id'], 'mtb_order_page_index');
            $table->index(['pair_run_id', 'portfolio_entry_rejected', 'open_date', 'id'], 'mtb_order_rejected_page_index');
            $table->foreign('pair_run_id', 'mtb_order_pair_run_fk')
                ->references('id')
                ->on('market_type_backtest_pair_run')
                ->cascadeOnDelete();
        });

        Schema::create('market_type_backtest_order_fill', function (Blueprint $table): void {
            $table->id();
            $table->unsignedBigInteger('order_history_id');
            $table->string('side', 8);
            $table->unsignedInteger('fill_index');
            $table->decimal('quantity', 30, 12);
            $table->decimal('price', 30, 12);
            $table->dateTime('filled_at');
            $table->string('source', 32);
            $table->decimal('requested_quantity', 30, 12);
            $table->decimal('remaining_quantity', 30, 12);
            $table->decimal('fill_ratio', 30, 12);
            $table->string('status', 24);
            $table->decimal('gross_profit_loss', 30, 12)->nullable();
            $table->decimal('profit_loss', 30, 12)->nullable();
            $table->decimal('capital_after', 30, 12)->nullable();
            $table->string('reason', 64)->nullable();
            $table->timestamps();
            $table->unique(['order_history_id', 'side', 'fill_index'], 'mtb_order_fill_identity');
            $table->index(['order_history_id', 'side', 'fill_index'], 'mtb_fill_order_index');
            $table->foreign('order_history_id', 'mtb_fill_order_fk')
                ->references('id')
                ->on('market_type_backtest_order_history')
                ->cascadeOnDelete();
        });

        Schema::create('market_type_backtest_order_observation', function (Blueprint $table): void {
            $table->id();
            $table->unsignedBigInteger('order_history_id');
            $table->string('observation_type', 32);
            $table->decimal('price', 30, 12);
            $table->dateTime('observed_at');
            $table->string('source', 32);
            $table->decimal('distance', 30, 12)->nullable();
            $table->timestamps();
            $table->unique(['order_history_id', 'observation_type'], 'mtb_order_observation_identity');
            $table->foreign('order_history_id', 'mtb_observation_order_fk')
                ->references('id')
                ->on('market_type_backtest_order_history')
                ->cascadeOnDelete();
        });

        Schema::create('market_type_backtest_trade_cost', function (Blueprint $table): void {
            $table->id();
            $table->unsignedBigInteger('order_history_id');
            $table->unsignedBigInteger('order_fill_id')->nullable();
            $table->string('component', 32);
            $table->decimal('amount', 30, 12);
            $table->timestamps();
            $table->index(['order_history_id', 'component'], 'mtb_cost_order_index');
            $table->index(['order_fill_id', 'component'], 'mtb_cost_fill_index');
            $table->foreign('order_history_id', 'mtb_cost_order_fk')
                ->references('id')
                ->on('market_type_backtest_order_history')
                ->cascadeOnDelete();
            $table->foreign('order_fill_id', 'mtb_cost_fill_fk')
                ->references('id')
                ->on('market_type_backtest_order_fill')
                ->cascadeOnDelete();
        });

        Schema::create('market_type_backtest_decision', function (Blueprint $table): void {
            $table->id();
            $table->unsignedBigInteger('pair_run_id');
            $table->unsignedInteger('decision_index');
            $table->unsignedBigInteger('candle_id');
            $table->unsignedBigInteger('pair_id');
            $table->unsignedBigInteger('timeframe_type_id');
            $table->dateTime('candle_at');
            $table->string('intrabar_phase', 24);
            $table->boolean('result');
            $table->string('signal', 16);
            $table->decimal('quantity', 30, 12)->nullable();
            $table->string('quantity_unit', 16);
            $table->decimal('stop_loss', 30, 12)->nullable();
            $table->decimal('take_profit', 30, 12)->nullable();
            $table->string('entry_order_status', 24);
            $table->decimal('entry_limit_price', 30, 12)->nullable();
            $table->string('entry_rejection_reason', 64)->nullable();
            $table->decimal('open', 30, 12);
            $table->decimal('high', 30, 12);
            $table->decimal('low', 30, 12);
            $table->decimal('close', 30, 12);
            $table->decimal('mid_low', 30, 12);
            $table->decimal('midpoint', 30, 12);
            $table->decimal('mid_high', 30, 12);
            $table->decimal('source_high', 30, 12);
            $table->decimal('source_low', 30, 12);
            $table->decimal('bid_open', 30, 12)->nullable();
            $table->decimal('bid_high', 30, 12)->nullable();
            $table->decimal('bid_low', 30, 12)->nullable();
            $table->decimal('bid_close', 30, 12)->nullable();
            $table->decimal('bid_mid_low', 30, 12)->nullable();
            $table->decimal('bid_midpoint', 30, 12)->nullable();
            $table->decimal('bid_mid_high', 30, 12)->nullable();
            $table->decimal('ask_open', 30, 12)->nullable();
            $table->decimal('ask_high', 30, 12)->nullable();
            $table->decimal('ask_low', 30, 12)->nullable();
            $table->decimal('ask_close', 30, 12)->nullable();
            $table->decimal('ask_mid_low', 30, 12)->nullable();
            $table->decimal('ask_midpoint', 30, 12)->nullable();
            $table->decimal('ask_mid_high', 30, 12)->nullable();
            $table->decimal('volume', 30, 12)->nullable();
            $table->string('volume_type', 24);
            $table->timestamps();
            $table->unique(['pair_run_id', 'decision_index'], 'mtb_decision_identity');
            $table->index(['pair_run_id', 'candle_at', 'id'], 'mtb_decision_page_index');
            $table->foreign('pair_run_id', 'mtb_decision_pair_run_fk')
                ->references('id')
                ->on('market_type_backtest_pair_run')
                ->cascadeOnDelete();
        });

        Schema::create('market_type_backtest_cash_flow', function (Blueprint $table): void {
            $table->id();
            $table->unsignedBigInteger('pair_run_id');
            $table->unsignedBigInteger('event_id');
            $table->unsignedBigInteger('order_key');
            $table->string('event_type', 32);
            $table->dateTime('ex_date')->nullable();
            $table->dateTime('recognized_at');
            $table->decimal('quantity', 30, 12);
            $table->decimal('amount_per_unit', 30, 12);
            $table->decimal('amount', 30, 12);
            $table->timestamps();
            $table->index(['pair_run_id', 'recognized_at', 'id'], 'mtb_cash_flow_page_index');
            $table->index(['pair_run_id', 'order_key'], 'mtb_cash_flow_order_index');
            $table->foreign('pair_run_id', 'mtb_cash_flow_pair_run_fk')
                ->references('id')
                ->on('market_type_backtest_pair_run')
                ->cascadeOnDelete();
        });
    }

    public function down(): void
    {
        Schema::dropIfExists('market_type_backtest_cash_flow');
        Schema::dropIfExists('market_type_backtest_decision');
        Schema::dropIfExists('market_type_backtest_trade_cost');
        Schema::dropIfExists('market_type_backtest_order_observation');
        Schema::dropIfExists('market_type_backtest_order_fill');
        Schema::dropIfExists('market_type_backtest_order_history');
        Schema::dropIfExists('market_type_backtest_pair_summary');
    }

    private function removeEmptyPartialTables(): void
    {
        $existingTables = array_values(array_filter(
            self::TABLES,
            static fn (string $table): bool => Schema::hasTable($table),
        ));

        if ($existingTables === []) {
            return;
        }

        foreach ($existingTables as $table) {
            if (DB::table($table)->exists()) {
                throw new RuntimeException(
                    'Cannot restart the normalized backtest migration because '.$table.' contains data.',
                );
            }
        }

        foreach (array_reverse(self::TABLES) as $table) {
            Schema::dropIfExists($table);
        }
    }
};
