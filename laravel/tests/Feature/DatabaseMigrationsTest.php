<?php

declare(strict_types=1);

namespace Tests\Feature;

use Illuminate\Foundation\Testing\RefreshDatabase;
use Illuminate\Support\Facades\DB;
use Illuminate\Support\Facades\Schema;
use Tests\TestCase;

class DatabaseMigrationsTest extends TestCase
{
    use RefreshDatabase;

    public function test_domain_migrations_create_tables_with_expected_columns(): void
    {
        $expectedColumns = [
            'market_type' => [
                'id',
                'name',
            ],
            'timeframe_type' => [
                'id',
                'name',
            ],
            'market_pair' => [
                'id',
                'market_type_id',
                'base',
                'quote',
                'contract_size',
                'quantity_unit',
                'tick_size',
                'tick_value',
                'minimum_quantity',
                'quantity_step',
                'initial_margin_rate',
            ],
            'market_price' => [
                'id',
                'pair_id',
                'price_date',
                'timeframe_type_id',
                'open',
                'close',
                'high',
                'low',
                'price_at_8',
                'bid_open',
                'bid_high',
                'bid_low',
                'bid_close',
                'ask_open',
                'ask_high',
                'ask_low',
                'ask_close',
                'volume',
                'volume_type',
            ],
            'market_pair_cash_flows' => [
                'id',
                'market_pair_id',
                'event_type',
                'amount_per_unit',
                'announced_at',
                'available_at',
                'ex_date',
                'record_date',
                'payable_at',
                'status',
                'source',
                'external_id',
                'created_at',
                'updated_at',
            ],
        ];

        foreach ($expectedColumns as $table => $columns) {
            $this->assertTrue(Schema::hasTable($table), "Missing table: {$table}");
            $this->assertSame($columns, Schema::getColumnListing($table), "Unexpected columns in {$table}");
        }

        $this->assertFalse(Schema::hasTable('country_economics_data'));
        $this->assertFalse(Schema::hasTable('economics_events'));
        $this->assertTrue(Schema::hasTable('sessions'));
        $this->assertFalse(Schema::hasTable('users'));
        $this->assertFalse(Schema::hasTable('password_reset_tokens'));
    }

    public function test_domain_migrations_apply_required_unique_and_index_constraints(): void
    {
        $marketTypeIndexes = collect(Schema::getIndexes('market_type'));
        $timeframeTypeIndexes = collect(Schema::getIndexes('timeframe_type'));
        $marketPairIndexes = collect(Schema::getIndexes('market_pair'));
        $marketPriceIndexes = collect(Schema::getIndexes('market_price'));

        $this->assertTrue($marketTypeIndexes->contains(
            fn (array $index): bool => $index['unique'] && $index['columns'] === ['name']
        ));
        $this->assertTrue($timeframeTypeIndexes->contains(
            fn (array $index): bool => $index['unique'] && $index['columns'] === ['name']
        ));
        $this->assertTrue($marketPairIndexes->contains(
            fn (array $index): bool => $index['columns'] === ['market_type_id']
        ));
        $this->assertTrue($marketPriceIndexes->contains(
            fn (array $index): bool => $index['columns'] === ['pair_id']
        ));
        $this->assertTrue($marketPriceIndexes->contains(
            fn (array $index): bool => $index['columns'] === ['timeframe_type_id']
        ));

        $cashFlowIndexes = collect(Schema::getIndexes('market_pair_cash_flows'));
        $cashFlowSessionIndexes = collect(Schema::getIndexes('market_pair_cash_flow_import_sessions'));

        $this->assertTrue($cashFlowIndexes->contains(
            fn (array $index): bool => $index['unique']
                && $index['columns'] === ['market_pair_id', 'external_id']
        ));
        $this->assertTrue($cashFlowSessionIndexes->contains(
            fn (array $index): bool => $index['unique'] && $index['columns'] === ['active_market_pair_id']
        ));
        $this->assertTrue($cashFlowSessionIndexes->contains(
            fn (array $index): bool => $index['unique'] && $index['columns'] === ['token_hash']
        ));
        $this->assertFalse(Schema::hasColumn('market_pair_cash_flows', 'payout_currency'));

        foreach (array_merge(
            array_column($cashFlowIndexes->all(), 'name'),
            array_column($cashFlowSessionIndexes->all(), 'name'),
        ) as $indexName) {
            $this->assertLessThanOrEqual(64, strlen($indexName), "Index name exceeds MySQL limit: {$indexName}");
        }
    }

    public function test_normalized_backtest_indexes_use_mysql_safe_names(): void
    {
        $this->assertFalse(Schema::hasColumn('market_type_backtest_pair_run', 'result'));

        foreach ([
            'market_type_backtest_pair_summary',
            'market_type_backtest_order_history',
            'market_type_backtest_order_fill',
            'market_type_backtest_order_observation',
            'market_type_backtest_trade_cost',
            'market_type_backtest_decision',
            'market_type_backtest_cash_flow',
        ] as $table) {
            foreach (Schema::getIndexes($table) as $index) {
                $this->assertLessThanOrEqual(
                    64,
                    strlen($index['name']),
                    "Index name exceeds MySQL limit: {$index['name']}",
                );
            }
        }
    }

    public function test_pair_result_migration_drops_the_legacy_json_column(): void
    {
        Schema::table('market_type_backtest_pair_run', function ($table): void {
            $table->json('result')->nullable();
        });

        $migration = require database_path(
            'migrations/2026_12_07_000000_drop_result_json_from_market_type_backtest_pair_run.php',
        );
        $migration->up();

        $this->assertFalse(Schema::hasColumn('market_type_backtest_pair_run', 'result'));
    }

    public function test_normalized_backtest_migration_recreates_empty_partial_tables(): void
    {
        $migration = require database_path(
            'migrations/2026_12_06_210000_create_normalized_market_type_backtest_results.php',
        );
        $migration->down();
        Schema::create('market_type_backtest_pair_summary', function ($table): void {
            $table->unsignedBigInteger('pair_run_id');
        });

        $migration->up();

        $this->assertTrue(Schema::hasColumn('market_type_backtest_pair_summary', 'initial_capital'));
        $this->assertTrue(Schema::hasTable('market_type_backtest_order_history'));
        $this->assertTrue(Schema::hasTable('market_type_backtest_cash_flow'));
    }

    public function test_normalized_backtest_migration_preserves_data_in_partial_tables(): void
    {
        $migration = require database_path(
            'migrations/2026_12_06_210000_create_normalized_market_type_backtest_results.php',
        );
        $migration->down();
        Schema::create('market_type_backtest_pair_summary', function ($table): void {
            $table->unsignedBigInteger('pair_run_id');
        });
        DB::table('market_type_backtest_pair_summary')->insert(['pair_run_id' => 42]);

        try {
            $migration->up();
            $this->fail('Expected migration to preserve data in a partial table.');
        } catch (\RuntimeException $exception) {
            $this->assertStringContainsString(
                'market_type_backtest_pair_summary contains data',
                $exception->getMessage(),
            );
        }

        $this->assertDatabaseHas('market_type_backtest_pair_summary', ['pair_run_id' => 42]);
    }

    public function test_all_category_backtest_migration_refuses_rollback_when_all_category_runs_exist(): void
    {
        DB::table('market_type_backtest_run')->insert([
            'market_type_id' => null,
            'market_type_name' => 'All Categories',
            'configuration' => json_encode([]),
            'total_pairs' => 0,
            'status' => 'completed',
            'created_at' => now(),
            'updated_at' => now(),
        ]);

        $migration = require database_path('migrations/2026_11_08_000000_allow_all_category_backtest_runs.php');

        try {
            $migration->down();
            $this->fail('Expected rollback to preserve the All Categories run.');
        } catch (\RuntimeException $exception) {
            $this->assertSame('Cannot roll back while All Categories backtest runs exist.', $exception->getMessage());
        }

        $this->assertTrue(DB::table('market_type_backtest_run')->whereNull('market_type_id')->exists());
    }

    public function test_cash_flow_migration_repairs_indexes_after_a_partial_mysql_migration_failure(): void
    {
        Schema::table('market_pair_cash_flow_import_sessions', function ($table): void {
            $table->dropUnique('cash_flow_sessions_active_pair_unique');
            $table->dropUnique('cash_flow_sessions_token_hash_unique');
            $table->dropIndex('market_pair_cash_flow_sessions_selection_index');
        });

        $migration = require database_path(
            'migrations/2026_11_04_000000_create_market_pair_cash_flows_and_import_sessions.php',
        );
        $migration->up();

        $this->assertTrue(Schema::hasIndex(
            'market_pair_cash_flow_import_sessions',
            ['active_market_pair_id'],
            'unique',
        ));
        $this->assertTrue(Schema::hasIndex(
            'market_pair_cash_flow_import_sessions',
            ['token_hash'],
            'unique',
        ));
        $this->assertTrue(Schema::hasIndex(
            'market_pair_cash_flow_import_sessions',
            'market_pair_cash_flow_sessions_selection_index',
        ));
    }

    public function test_bid_ask_migration_backfills_quote_ohlc_using_legacy_spread(): void
    {
        $migration = require database_path('migrations/2026_10_11_000001_expand_market_price_bid_ask_ohlc.php');
        $migration->down();

        $id = DB::table('market_price')->insertGetId([
            'pair_id' => 1,
            'price_date' => '2026-10-10 00:00:00',
            'timeframe_type_id' => 1,
            'open' => '1.098000',
            'high' => '1.102000',
            'low' => '1.097000',
            'close' => '1.100000',
            'bid' => '1.099000',
            'ask' => '1.101000',
        ]);

        $migration->up();
        $price = DB::table('market_price')->find($id);

        $this->assertEqualsWithDelta(1.097, (float) $price->bid_open, 0.000001);
        $this->assertEqualsWithDelta(1.101, (float) $price->bid_high, 0.000001);
        $this->assertEqualsWithDelta(1.096, (float) $price->bid_low, 0.000001);
        $this->assertEqualsWithDelta(1.099, (float) $price->bid_close, 0.000001);
        $this->assertEqualsWithDelta(1.099, (float) $price->ask_open, 0.000001);
        $this->assertEqualsWithDelta(1.103, (float) $price->ask_high, 0.000001);
        $this->assertEqualsWithDelta(1.098, (float) $price->ask_low, 0.000001);
        $this->assertEqualsWithDelta(1.101, (float) $price->ask_close, 0.000001);
    }
}
