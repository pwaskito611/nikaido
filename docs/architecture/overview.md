# Architecture overview

Nikaido keeps Laravel's application modules and Laravel-specific adapters in
`laravel/app/`. Strategy boundary types live in `src/`; the built-in strategy
used by backtests is implemented in the native C++23 engine.
Framework infrastructure is encapsulated in `laravel/`; Composer and the
primary environment files remain at the repository root.

## Root layout

| Location | Responsibility |
|---|---|
| [`laravel/app/Feature/`](../../laravel/app/Feature/) | Laravel-facing features: controllers, routes, actions, requests, repositories, Eloquent models, jobs, and backtest/evaluation workflows. |
| [`laravel/app/Platform/Strategy/`](../../laravel/app/Platform/Strategy/) | Laravel adapter that marshals each backtest strategy event and current capital to the C++ strategy entry point through the native ABI. |
| [`src/main.cpp`](../../src/main.cpp) | C++23 built-in strategy entry point; it evaluates a single event and explicit prior state. |
| [`src/Strategy/`](../../src/Strategy/) | C++ strategy enums and data types consumed by the strategy entry point. |
| [`native/modules/events-runner/`](../../native/modules/events-runner/) | C++ event-sequence orchestration over the single-event strategy; not yet used by the production backtest path. |
| [`native/modules/backtest/`](../../native/modules/backtest/) | Owns database-backed one-shot backtest execution, strategy event iteration, orders, fills, and capital simulation. |
| [`native/modules/evaluation/`](../../native/modules/evaluation/) | Owns evaluation calculations and persisted evaluation workflows exposed by the native CLI. |
| [`native/platform/ffi/`](../../native/platform/ffi/) | Versioned C ABI declarations and native ABI tests used internally by the CLI. |
| [`native/shared/`](../../native/shared/) | Small numerical primitives shared by native modules. |
| [`native/cmake/`](../../native/cmake/) | Shared native compiler and target build configuration. |
| [`native/third-party/`](../../native/third-party/) | Vendored native dependencies used by concrete kernels. |
| [`native/CMakeLists.txt`](../../native/CMakeLists.txt) | C++23 build entry point for the native library and module tests. |
| [`laravel/app/Platform/Strategy/Contracts/`](../../laravel/app/Platform/Strategy/Contracts/) | PHP boundary DTOs used to carry Laravel event/context data to and from the native adapter. |
| [`laravel/`](../../laravel/) | Laravel bootstrap/configuration, routes, migrations, public entry point, Blade/frontend resources, tests, and framework storage. |
| [Root `composer.json`](../../composer.json), `composer.lock`, and `phpunit.xml` | The single dependency project, autoload configuration, and test-runner configuration. `vendor/` remains at the root. |
| [Root `.env.example`](../../.env.example) | Shared environment template; Laravel loads the root `.env` regardless of the current working directory. |

The root `artisan` wrapper preserves administrative commands and delegates to
[`laravel/artisan`](../../laravel/artisan). Neither entry point runs strategies.

## Feature ownership

| Feature | Responsibility |
|---|---|
| [`Backtest`](../../laravel/app/Feature/Backtest/) | UI/API backtest entry points, execution configuration, simulation, pair jobs, and persisted market-type runs. |
| [`Evaluation`](../../laravel/app/Feature/Evaluation/) | Analysis and presentation of backtest results, including cluster, stress, and Monte Carlo evaluation. |
| [`MarketTypes`](../../laravel/app/Feature/MarketTypes/) | Market-type Workbench endpoints and persistence. |
| [`MarketPairs`](../../laravel/app/Feature/MarketPairs/) | Pair definitions, persistence, relationships, and market-data selection. |
| [`Timeframes`](../../laravel/app/Feature/Timeframes/) | Timeframe Workbench endpoints and persistence. |
| [`MarketPrice`](../../laravel/app/Feature/MarketPrice/) | Market-price CRUD, candle queries, and import persistence. |
| [`DataImport`](../../laravel/app/Feature/DataImport/) | Authenticated pushed-data ingestion and import-session handling. |
| [`MarketExploration`](../../laravel/app/Feature/MarketExploration/) | Market selection and candle data preparation for the Workbench. |
| [`Dashboard`](../../laravel/app/Feature/Dashboard/) | Workbench landing page. |
| [`Laravel infrastructure`](../../laravel/app/Platform/) | Laravel-specific strategy bridge and process commands. |

## Bootstrap and execution

Laravel HTTP and Artisan entry points load the root Composer autoloader and
[`laravel/bootstrap/app.php`](../../laravel/bootstrap/app.php). Laravel uses
the repository root as its base path for the single Composer project, while
its application code, bootstrap, configuration, database, public assets,
resources, and storage paths are located under `laravel/`. The root `.env` is
loaded regardless of the current working directory.

The UI remains the strategy execution interface:

```mermaid
flowchart LR
    User["User"] --> UI["Workbench UI"]
    UI --> Laravel["Laravel HTTP route"]
    Laravel --> Controller["Backtest controller"]
    Controller --> Action["Backtest Action"]
    Action --> Process["Specific-pair backtest process"]
    Process --> Adapter["laravel/app/Platform/Strategy"]
    Adapter --> Native["Versioned C ABI adapter"]
    Native --> Strategy["src/main.cpp C++ strategy"]
    Strategy --> Native
    Native --> Adapter
    Adapter --> Process
    Process --> Result["Backtest result"]
    Result --> Session["Session / persisted market-type run"]
    Session --> Evaluation["Evaluation route and UI"]
```

For a single-pair run, the Backtest controller receives the UI submission and
the Action loads market data before invoking the simulation process. The
process delegates each strategy decision through the Laravel adapter to the
C++23 strategy kernel while carrying an explicit native state buffer between
intrabar events. Strategy computation lives in `src/main.cpp`; the Laravel
adapter marshals its PHP boundary DTOs through the C ABI. The result is retained in the browser session
and displayed by the Evaluation UI.
Market-type submissions dispatch queued pair jobs; their persisted results
can be reopened through the same UI. No CLI strategy execution workflow is
introduced.

Laravel owns HTTP routing, dependency injection, validation, Blade rendering,
Eloquent persistence, database migrations, and queue infrastructure.
Repositories keep SQL selection and pagination at the database boundary;
Exact collections and Query support internal in-memory processing. Strategy
code in `src/` must not depend on Laravel models or HTTP lifecycle concerns.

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
