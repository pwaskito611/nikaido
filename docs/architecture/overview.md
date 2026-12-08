# Architecture overview

Nikaido keeps Laravel's application modules in `laravel/app/` and active
backtest execution in the Rust microservice under `native/`. The built-in
strategy is a Rust library in root `src/`, called directly by the service's
event loop. Composer and the primary environment files remain at the
repository root.

## Root layout

| Location | Responsibility |
|---|---|
| [`laravel/app/Feature/`](../../laravel/app/Feature/) | Laravel-facing features: controllers, routes, actions, requests, repositories, Eloquent models, jobs, and backtest/evaluation workflows. |
| [`native/modules/backtest/backtest/`](../../native/modules/backtest/backtest/) | Rust database-backed backtest service: built-in strategy, candle/event iteration, orders, fills, capital synchronization, and persisted pair results. |
| [`native/control-plane/`](../../native/control-plane/) | Routes versioned CLI requests to the independent Rust microservices. |
| [`native/modules/evaluation/`](../../native/modules/evaluation/) | Rust evaluation microservice and its calculations. |
| [`src/`](../../src/) | Rust `nikaido-strategy` library called by the backtest service's intrabar event loop. |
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
    Action --> Control["Rust control plane"]
    Control --> Backtest["Rust backtest service"]
    Backtest --> Strategy["Built-in Rust strategy"]
    Strategy --> Backtest
    Backtest --> Result["Backtest result"]
    Result --> Session["Session / persisted market-type run"]
    Session --> EvalCLI["Rust evaluation CLI"]
    EvalCLI --> Evaluation["Evaluation route and UI"]
```

For a Workbench run, Laravel validates settings and dispatches a queued pair
job. It sends a versioned request to the Rust control plane, which forwards it
to the Rust backtest service. The service loads required market data from the
configured database and evaluates its built-in Rust strategy directly during
ordered intrabar events. With multiple CPU processes configured, the service
splits candle timestamps into ranges, warms each worker from preceding candles,
then merges and synchronizes worker results before persisting one result.
The specific-pair API can return the same result JSON without creating a
persisted Workbench run. Evaluation microservices load and calculate persisted
results through their own CLI contracts.

Laravel owns HTTP routing, dependency injection, validation, Blade rendering,
Eloquent persistence, database migrations, and queue infrastructure. The Rust
backtest service loads its database snapshot directly; Rust evaluation
microservices handle evaluation requests. Strategy and runtime code must not
depend on Laravel models or HTTP lifecycle concerns. The active backtest path
has no strategy shared library, C ABI, or FFI dependency.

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
