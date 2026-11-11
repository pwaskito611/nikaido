# Architecture overview

Nikaido keeps Laravel's application modules in `laravel/app/` and its strategy
and backtest/evaluation compute core in C++23 under `src/` and `native/`.
Laravel provides the Workbench UI, run configuration, persistence, and queue
orchestration; the standalone native engine executes strategy, backtest, and
evaluation work. Composer and the primary environment files remain at the
repository root.

## Root layout

| Location | Responsibility |
|---|---|
| [`laravel/app/Feature/`](../../laravel/app/Feature/) | Laravel-facing features: controllers, routes, actions, requests, repositories, Eloquent models, jobs, and backtest/evaluation workflows. |
| [`src/main.cpp`](../../src/main.cpp) | C++23 illustrative strategy entry point; it evaluates one event and explicit prior state. |
| [`src/Strategy/`](../../src/Strategy/) | C++ strategy implementation, state, and domain types for the built-in plugin. |
| [`native/platform/strategy/`](../../native/platform/strategy/) | Native strategy-plugin loader and versioned plugin ABI declarations. |
| [`native/modules/backtest/`](../../native/modules/backtest/) | Owns database-backed one-shot backtest execution, strategy event iteration, orders, fills, and capital simulation. |
| [`native/modules/evaluation/`](../../native/modules/evaluation/) | Owns evaluation calculations and persisted/session workflows exposed by the native CLI. |
| [`native/platform/ffi/`](../../native/platform/ffi/) | Versioned C ABI declarations and native ABI tests used internally by the CLI. |
| [`native/shared/`](../../native/shared/) | Small numerical primitives shared by native modules. |
| [`native/cmake/`](../../native/cmake/) | Shared native compiler and target build configuration. |
| [`native/third-party/`](../../native/third-party/) | Vendored native dependencies used by concrete kernels. |
| [`native/CMakeLists.txt`](../../native/CMakeLists.txt) | C++23 build entry point for the native library and module tests. |
| [`laravel/`](../../laravel/) | Laravel bootstrap/configuration, routes, migrations, public entry point, Blade/frontend resources, tests, and framework storage. |
| [Root `composer.json`](../../composer.json), `composer.lock`, and `phpunit.xml` | The single dependency project, autoload configuration, and test-runner configuration. `vendor/` remains at the root. |
| [Root `.env.example`](../../.env.example) | Shared environment template; Laravel loads the root `.env` regardless of the current working directory. |

The root `artisan` wrapper preserves administrative commands and delegates to
[`laravel/artisan`](../../laravel/artisan). Neither entry point runs strategies.

## Feature ownership

| Feature | Responsibility |
|---|---|
| [`Backtest`](../../laravel/app/Feature/Backtest/) | UI/API backtest entry points, request/configuration validation, pair jobs, and persisted run orchestration. |
| [`Evaluation`](../../laravel/app/Feature/Evaluation/) | Evaluation request validation, native result loading, and presentation mapping. |
| [`MarketTypes`](../../laravel/app/Feature/MarketTypes/) | Market-type Workbench endpoints and persistence. |
| [`MarketPairs`](../../laravel/app/Feature/MarketPairs/) | Pair definitions, persistence, relationships, and market-data selection. |
| [`Timeframes`](../../laravel/app/Feature/Timeframes/) | Timeframe Workbench endpoints and persistence. |
| [`MarketPrice`](../../laravel/app/Feature/MarketPrice/) | Market-price CRUD, candle queries, and import persistence. |
| [`DataImport`](../../laravel/app/Feature/DataImport/) | Authenticated pushed-data ingestion and import-session handling. |
| [`MarketExploration`](../../laravel/app/Feature/MarketExploration/) | Market selection and candle data preparation for the Workbench. |
| [`Dashboard`](../../laravel/app/Feature/Dashboard/) | Workbench landing page. |
| [`Laravel infrastructure`](../../laravel/app/Platform/) | Native CLI process adapter and application process commands. |

## Bootstrap and execution

Laravel HTTP and Artisan entry points load the root Composer autoloader and
[`laravel/bootstrap/app.php`](../../laravel/bootstrap/app.php). Laravel uses
the repository root as its base path for the single Composer project, while
its application code, bootstrap, configuration, database, public assets,
resources, and storage paths are located under `laravel/`. The root `.env` is
loaded regardless of the current working directory.

The UI configures and starts strategy runs:

```mermaid
flowchart LR
    User["User"] --> UI["Workbench UI"]
    UI --> Laravel["Laravel HTTP route"]
    Laravel --> Controller["Backtest controller"]
    Controller --> Action["Backtest Action"]
    Action --> CLI["nikaido-engine CLI"]
    CLI --> Native["C++ backtest runtime"]
    Native --> Strategy["Loaded C++ strategy plugin"]
    Strategy --> Native
    Native --> Result["Backtest result"]
    Result --> Session["Session / persisted market-type run"]
    Session --> EvalCLI["Native evaluation CLI"]
    EvalCLI --> Evaluation["Evaluation route and UI"]
```

For a Workbench run, Laravel validates settings and dispatches a queued pair
job. The native CLI loads required market data from the configured database,
calls the selected plugin for ordered intrabar events, runs execution, and
persists the serialized result when given a pair-run ID. The plugin and
backtest runtime communicate within the native process; PHP does not receive a
callback per strategy event. The specific-pair API can return the same result
JSON without creating a persisted Workbench run. Evaluation pages ask the
native CLI to load and calculate persisted results.

Laravel owns HTTP routing, dependency injection, validation, Blade rendering,
Eloquent persistence, database migrations, and queue infrastructure. Native
repositories perform database-backed market-data/result loading needed by
native operations. Strategy and native feature code must not depend on
Laravel models or HTTP lifecycle concerns.

## Tests and operational boundaries

PHPUnit configuration is at the root in [`phpunit.xml`](../../phpunit.xml);
test code lives in [`laravel/tests/`](../../laravel/tests/). The Composer test
script and root `php artisan test` wrapper run the existing suites. Migrations,
seeders, runtime storage, and the public entry point are under `laravel/`.

Run Laravel administrative commands from the repository root, for example
`php artisan migrate` or `php artisan route:list`. Use the Workbench to select
and execute strategies. See the [commands reference](../reference/commands.md),
[strategy guide](../user-guide/strategies.md), and
[running backtests guide](../user-guide/running-backtests.md) for user-facing
workflows.
