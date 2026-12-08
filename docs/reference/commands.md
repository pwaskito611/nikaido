# Commands

This page lists the Nikaido-specific commands and the Laravel/Composer
operations used to set up, test, migrate, and operate this application. It is
based on the root `composer.json`, the registered Artisan commands, and the
command implementations.

For PHP, frontend, database-driver, and environment setup requirements, see
[Installation](../getting-started/installation.md) and
[Configuration](../getting-started/configuration.md).

## Nikaido-specific Artisan commands

| Command | Arguments and options | Effect |
|---|---|---|
| `php artisan nikaido:setup` | None | Creates `.env` and the configured SQLite database file when missing, generates an application key if needed, tests and builds the Rust control plane and native services, then applies migrations with `--force`. Requires Rust/Cargo. |
| `php artisan nikaido:start` | `--host=127.0.0.1`, `--port=8000` | Starts Laravel's development server and a supervised queue worker. |
| `php artisan nikaido:stop` | None | Stops this project's queue workers and managed server, then clears pending jobs from the configured queue connection. |

`--host` must not be empty. `--port` must parse as an integer from 1 through
65535. The host is passed to Laravel's development server without further
address validation.

The start and stop commands require Linux, `/proc`, the PHP POSIX extension,
and `nohup`. Starting the supervised worker also requires the PHP PCNTL
extension. The manager records PIDs and writes logs to
`laravel/storage/logs/nikaido-server.log` and
`laravel/storage/logs/nikaido-worker.log`.
Startup errors are reported by the command; if starting either process fails,
the manager attempts to stop any process it started during that invocation.
Stopping finds this project's `queue:work`, `queue:listen`, and Nikaido worker
supervisor processes under the current OS user. It sends `SIGTERM`, waits up to
five seconds, then sends `SIGKILL` to remaining workers. It stops the managed
server before clearing queued work. These are development process helpers, not
a production process supervisor.

`nikaido:stop` is destructive: it removes pending and reserved jobs from the
configured queue. For a database queue, it clears every queue name in the
configured jobs table and marks unfinished job batches cancelled. Other
clearable drivers clear their configured queue name. The `failed_jobs` history
is preserved. A queue driver that does not support clearing causes the command
to report an error after workers and the managed server have been stopped.
These are development process helpers, not a production process supervisor.

The supervisor runs `php artisan queue:work --tries=1 --timeout=0 --max-jobs=1`
and restarts the worker after each job. Starting a fresh process for every job
ensures code changes are loaded before the next queued pair backtest. The
supervisor waits one second before restarting after an unexpected worker exit.
This does not retry a job Laravel has already marked failed; job retry behavior
remains controlled by `--tries=1` and the queue connection. Market-type
backtests require a queue connection other than `sync`; see
[Concurrency](../features/concurrency.md).

## Setup and development

| Command | Definition and effect |
|---|---|
| `composer run setup` | Composer script: installs PHP dependencies, creates the root `.env` if absent, runs `php artisan nikaido:setup`, installs frontend dependencies under `laravel/`, and builds assets. |
| `composer run dev` | Runs `php artisan serve`, `php artisan queue:listen --tries=1 --timeout=0`, `php artisan pail --timeout=0`, and Vite through the frontend package's `dev:all` script. Requires frontend dependencies. |
| `php artisan key:generate` | Generates the Laravel application key in the environment file. The Composer setup script invokes it. |
| `php artisan nikaido:start --host=127.0.0.1 --port=8080` | Example of overriding the managed server's default host and port. |

Backtest and evaluation requests run through the Rust control plane and their
respective service processes. Laravel invokes these services through the
versioned JSON CLI contract; it does not load a native shared library or
require PHP FFI/preload configuration. Failed service responses are appended
as JSON lines to the git-ignored `logs/native_error.log`; service stdout and
stderr are still forwarded to Laravel.
Persisted stress-evaluation validation errors include the failing JSON field
path in the message without logging the field's value.

The two development entry points use different queue commands: `composer run
dev` uses `queue:listen`, while `nikaido:start` uses `queue:work`. Both start a
worker. Neither custom Nikaido command imports data or runs a backtest; those
operations are exposed through the Workbench and the HTTP routes described in
[Routes and controllers](routes-and-controllers.md).

## Database and queue operations

These are Laravel Artisan commands, not Nikaido-specific command definitions:

| Command | Use |
|---|---|
| `php artisan migrate` | Apply pending migrations to the configured database. |
| `php artisan migrate:status` | Show which migrations have run. |
| `php artisan migrate:rollback` | Roll back the last migration batch. This changes the schema and may remove data; inspect the migrations and database before using it. |
| `php artisan queue:work` | Process queued jobs. Use the configured queue connection and keep a worker running for market-type backtests. |
| `php artisan queue:failed` | List failed queued jobs. |
| `php artisan queue:retry <id>` | Retry a failed job by its identifier. |

The queue tables are created by the repository's Laravel queue migration.
Changing the queue connection or running a worker is an operational choice;
the application does not provide a custom queue-management command.

## Tests and configuration cache

The configured test suites are PHPUnit's `Unit` and `Feature` suites:

```sh
php artisan test --compact
php artisan test --compact --testsuite=Unit
php artisan test --compact --testsuite=Feature
composer test
```

`composer test` clears Laravel's configuration cache and runs
`php artisan test`. The test database and environment overrides are defined in
the root [`phpunit.xml`](../../phpunit.xml); see
[Testing architecture](../architecture/testing-architecture.md) for their
scope and limitations.

`php artisan config:clear` removes a cached Laravel configuration file. Use it
after changing `.env` when configuration caching is in effect; ordinary local
development does not require `config:cache`.

## Other Artisan commands

The application also exposes Laravel's standard Artisan command set, including
`route:list`, `db:table`, `make:*`, and `queue:*`. They are provided by Laravel
or installed packages, not custom Nikaido command implementations. To inspect
the exact commands available in the current environment, run:

```sh
php artisan list
```
