# Running Tests

Nikaido uses PHPUnit through Laravel's Artisan test command. The development
dependency constraint is PHPUnit `^11.5.50`; `composer.lock` currently resolves
it to PHPUnit `11.5.57`.

## Test layout and environment

- `laravel/tests/Unit/` covers domain calculations, configuration objects, strategy
  behavior, execution helpers, and analysis logic.
- `laravel/tests/Feature/` covers Laravel-facing behavior such as data import,
  migrations, repositories, Workbench requests, and backtest flows.
- `laravel/tests/TestCase.php` provides the Laravel test application base class.

Root `phpunit.xml` configures the test environment to use SQLite `:memory:`,
`APP_ENV=testing`, array-backed cache and sessions, and a synchronous queue.
Feature tests therefore do not need the local development database, a running
MySQL service, the Nikaido queue worker, or external provider credentials.
Database tests create their own test state; do not migrate or seed the
development database just to run PHPUnit.

## Run the complete suite

From the project root:

```sh
php artisan test --compact
```

The command runs both configured suites. A successful exit status and a
passing PHPUnit summary indicate that the executed tests passed; a partial run
or a filtered test is not evidence that the full suite passed.
Run `php artisan nikaido:setup` first on a fresh checkout to build and test the
Rust CLI services. The backtest service uses its built-in Rust strategy
directly.

The Composer script is also available:

```sh
composer test
```

It clears Laravel's configuration cache and then runs `php artisan test`.

## Run focused tests

Run either suite by name:

```sh
php artisan test --compact --testsuite=Unit
php artisan test --compact --testsuite=Feature
```

Rust control-plane and service tests use Cargo:

```sh
cargo test --manifest-path native/control-plane/Cargo.toml --all-targets
cargo test --manifest-path native/modules/backtest/backtest/Cargo.toml --all-targets
cargo test --manifest-path native/modules/evaluation/session-evaluation-page/Cargo.toml --all-targets
```

The session evaluation page CLI is routed through the Rust control plane.
Persisted overall evaluation is routed through the same control plane and
feeds its combined output to the session evaluation page service.

Pass a test file to limit the run, or use PHPUnit's test-name filter:

```sh
php artisan test --compact laravel/tests/Unit/Platform/Native/NativeEngineTest.php
php artisan test --compact --filter=SpecificPairBacktest
```

Useful focused tests include:

- `native/modules/backtest/backtest/src/process/run_backtest_runtime.rs` and
  `src/src/strategy.rs` for Rust strategy execution and runtime behavior.
- `native/modules/backtest/backtest/tests/cli_contract.rs` and
  `result_serializer_contract.rs` for the CLI and result contracts.
- `native/modules/evaluation/session-evaluation-page/tests/contract/` for the
  session page response and CLI contracts.
- `native/modules/evaluation/monte-carlo/tests/unit/process/monte_carlo_test.rs`
  for Monte Carlo behavior.
- `laravel/tests/Feature/BacktestCliRoutingFeatureTest.php` for Laravel's
  Rust control-plane routing.
- `laravel/tests/Unit/Platform/Native/NativeEngineTest.php` for Laravel's
  native process contracts.
- `laravel/tests/Unit/Workbench/Domain/MarketTypeBacktests/PortfolioCapitalSynchronizationDomainTest.php`
  for chronological shared-capital allocation.
- `laravel/tests/Feature/RunSpecificPairBacktestActionFeatureTest.php` for the specific
  pair workflow.
- `laravel/tests/Feature/DataImportFeatureTest.php` for incoming and external data
  import behavior.

Use a focused test when changing one behavior, then run the relevant PHPUnit
test and Rust Cargo target for changes spanning the application/backtest
boundary. Run the full Laravel and Rust suites for changes affecting shared
execution paths.

## Interpret failures

- **Missing test dependencies:** run `composer install` and confirm the PHP
  executable used by Composer and Artisan satisfies Composer's PHP `^8.2`
  requirement (PHP 8.2 through 8.x). Use
  `composer check-platform-reqs` to identify missing PHP extensions.
- **SQLite driver errors:** install/enable `pdo_sqlite` for the CLI PHP version.
  The test suite uses in-memory SQLite even if `.env` selects MySQL.
- **Test tries to connect to MySQL or Redis:** check that
  `phpunit.xml` is being loaded. Clear a stale Laravel configuration cache with `php artisan
  config:clear`, then rerun the tests.
- **External API or queue is unavailable:** feature tests should use their
  test configuration and do not require provider credentials or a running
  queue worker. Check the failure trace for an accidentally invoked live
  integration before changing local service settings.
- **Migration or database-state failure:** inspect the failing test and its
  database-refresh setup. PHPUnit's `:memory:` database is separate for a test
  run; avoid “fixing” this by resetting the local development database.
- **Assertion failure:** use the first failing assertion and its test fixture
  as the diagnostic. Do not treat a passing subset as a passing full suite.

Tests validate implementation behavior against their fixtures; they do not
validate the quality or completeness of a user's external historical data, and
they do not establish future trading performance.
