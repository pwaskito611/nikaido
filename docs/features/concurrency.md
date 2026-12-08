# Queued execution and concurrency

## What can execute concurrently

Workbench single-pair and market-type runs both create queued pair jobs. The
specific-pair API endpoint is a separate synchronous request. The Workbench
initiator rejects the `sync` queue driver rather than running its backtest
inline. With multiple queue workers, separate pair jobs may run concurrently.
By default each pair simulation processes candles sequentially; its optional
CPU workers can also split one pair's candle history into separate ranges, as
described below. Nikaido does not run a single strategy instance concurrently
across instruments. The synchronous API disables PHP's execution time limit,
but external server, proxy, client, and OS limits still apply.

Evaluation result requests (session, persisted pair, and persisted overall)
also disable PHP's execution time limit. The Laravel native-engine adapter
does not impose a process timeout on evaluation CLI calls, so large Monte Carlo,
stress, cluster, and result-page workloads can finish without PHP or Symfony
Process terminating them based on elapsed time. Web-server, reverse-proxy,
client, database, and operating-system limits remain external and must be
configured separately if they should also permit arbitrarily long requests.

The market-type initiator refuses the `sync` queue driver. The configured
queue must be asynchronous and a worker must be available. The default
development startup starts a worker; see [Installation](../getting-started/installation.md)
and [Running backtests](../user-guide/running-backtests.md). The custom
development process commands and relevant Laravel queue operations are listed
in [Commands](../reference/commands.md).

## CPU workers within one pair

The backtest request's `runtime.cpu_process_count` controls subprocess
parallelism for a single pair. It defaults to `1` and accepts `1`–`64`.
Values above one split unique candle timestamps into balanced, non-overlapping
ranges. Each worker warms its strategy state and processes its assigned range;
the parent then merges results and replays portfolio events to synchronize
capital. This is post-simulation synchronization, not one shared live strategy
or portfolio across workers. The request fails with
`insufficient_parallel_work` if it cannot start the exact requested number of
workers.

Multi-worker execution requires Linux and an administrator-prepared, dedicated
cgroup v2 cpuset partition in `isolated` mode. Configure
`NIKAIDO_BACKTEST_CPU_CGROUP` and `NIKAIDO_BACKTEST_CPU_LOCK_DIR` in the
service environment; these are not request fields. The service reserves the
partition, checks for enough whole physical cores (including SMT siblings),
and pins each worker to a different core. Do not put unrelated processes in
the partition. See [parallel processing in the backtest engine guide](backtest-engine.md#parallel-processing)
for operational requirements and failure conditions.

CPU workers multiply resource use across concurrently queued pair jobs. Keep
the count at one for multi-pair runs unless the host has capacity for both
queue-level and per-pair parallelism.

## Work partitioning and synchronization

The parent action creates a persisted parent run and pending pair-run records
inside a database transaction, in batches of up to 250 records. It then
dispatches one `RunMarketTypeBacktestPairJob` per pending pair. A job reloads
the saved configuration, adds its pair ID, and invokes the configured
single-pair action. Successful results are stored in normalized relational
tables, not as JSON on pair-run rows.

Pair job completion order does not define combined capital order. The
persisted overall-evaluation service reads normalized pair results and
reconstructs portfolio events sorted by timestamp, with exits before entries
at equal timestamps and stable pair/order/event tie breaks. Shared-capital
allocation is a sequential replay after pair jobs complete; it is not
concurrent mutation of a shared live capital object. See
[multi-pair backtesting](multi-pair-backtesting.md) and
[shared capital](shared-capital.md).

## Locks, transactions, retries, and failures

Each pair job uses Laravel's `WithoutOverlapping` middleware with a lock key
based on pair-run ID, release after 10 seconds, and expiry after 75 seconds.
The job timeout is 60 seconds, it allows three tries, and its backoff schedule
is 5, 15, and 30 seconds. Already-terminal (`succeeded` or `failed`) pair
records are no-ops on duplicate delivery. Result recording locks the pair-run
row in a DB transaction, avoids overwriting terminal results, updates the
parent under lock, and marks it completed only when terminal pair count
matches the parent total.

Dispatch exceptions are logged with run and pair-run IDs and mark only that
pair failed. Each failed job attempt logs its run, category, pair, attempt
number, exception class/message, and stack trace; the terminal failure log
includes the pair-run ID. The persisted failure message remains generic, so
use the application log to identify and diagnose the failure. A run with
failed pairs finishes as `completed_with_failures`, retaining successful pair
results.
There is no guarantee that an asynchronous queue backend, database, or worker
is itself available, and the feature does not provide automatic repair for
stale infrastructure or partial external failures.

The queue connection's retry/visibility settings must be compatible with job
runtime and lock expiry. Correctness is guarded at the pair-run record and
aggregation boundaries, but multiple queue workers alone do not guarantee
correct parallel portfolio behavior; the timestamp replay is what defines
the final shared-capital allocation.

## Operational verification and limitations

Use multiple workers only when the selected queue backend and database can
support concurrent jobs. Check parent/pair statuses, failure messages, queue
logs, and Laravel logs before treating an overall result as complete. An
empty eligible set completes immediately with zero pair jobs, while a failed
pair is distinct from a zero-trade success.

Concurrency and duplicate-delivery behavior are tested in
[`MarketTypeBacktestTest`](../../laravel/tests/Feature/MarketTypeBacktestTest.php),
including synchronous queue rejection and a terminal duplicate delivery.
Ordering and allocation tests are in
[`PortfolioCapitalSynchronizationDomainTest`](../../laravel/tests/Unit/Workbench/Domain/MarketTypeBacktests/PortfolioCapitalSynchronizationDomainTest.php).

Related: [multi-pair backtesting](multi-pair-backtesting.md),
[shared capital](shared-capital.md), and
[Running tests](../getting-started/running-tests.md). The end-to-end request
and job path is diagrammed in
[Application flows](../architecture/application-flow.md#market-type-queued-backtest).
