<?php

declare(strict_types=1);

namespace Tests\Unit\Platform;

use App\Platform\Console\NikaidoProcessManager;
use Illuminate\Database\Schema\Blueprint;
use Illuminate\Foundation\Testing\RefreshDatabase;
use Illuminate\Support\Facades\DB;
use Illuminate\Support\Facades\Schema;
use Illuminate\Support\Str;
use Tests\TestCase;

class NikaidoProcessManagerTest extends TestCase
{
    use RefreshDatabase;

    private const QUEUE_TABLE = 'nikaido_queue_clear_test_jobs';

    protected function setUp(): void
    {
        parent::setUp();

        config([
            'queue.default' => 'database',
            'queue.connections.database.connection' => null,
            'queue.connections.database.table' => self::QUEUE_TABLE,
            'queue.connections.database.queue' => 'default',
        ]);

        Schema::create(self::QUEUE_TABLE, static function (Blueprint $table): void {
            $table->id();
            $table->string('queue')->index();
            $table->longText('payload');
            $table->unsignedTinyInteger('attempts');
            $table->unsignedInteger('reserved_at')->nullable();
            $table->unsignedInteger('available_at');
            $table->unsignedInteger('created_at');
        });
    }

    public function test_it_clears_all_database_queue_names_without_deleting_failed_job_history(): void
    {
        $this->insertQueuedJob('default');
        $this->insertQueuedJob('high');
        $this->insertQueuedJob('imports');
        DB::table('job_batches')->insert([
            'id' => 'pending-batch',
            'name' => 'Pending batch',
            'total_jobs' => 3,
            'pending_jobs' => 3,
            'failed_jobs' => 0,
            'failed_job_ids' => '[]',
            'options' => null,
            'cancelled_at' => null,
            'created_at' => now()->timestamp,
            'finished_at' => null,
        ]);
        DB::table('failed_jobs')->insert([
            'uuid' => (string) Str::uuid(),
            'connection' => 'database',
            'queue' => 'default',
            'payload' => '{}',
            'exception' => 'Preserved failure record',
            'failed_at' => now(),
        ]);

        $deletedJobs = (new NikaidoProcessManager)->clearQueuedJobs();

        $this->assertSame(3, $deletedJobs);
        $this->assertDatabaseCount(self::QUEUE_TABLE, 0);
        $this->assertDatabaseHas('failed_jobs', ['exception' => 'Preserved failure record']);
        $this->assertNotNull(DB::table('job_batches')->where('id', 'pending-batch')->value('cancelled_at'));
    }

    private function insertQueuedJob(string $queue): void
    {
        DB::table(self::QUEUE_TABLE)->insert([
            'queue' => $queue,
            'payload' => '{}',
            'attempts' => 0,
            'reserved_at' => null,
            'available_at' => now()->timestamp,
            'created_at' => now()->timestamp,
        ]);
    }
}
