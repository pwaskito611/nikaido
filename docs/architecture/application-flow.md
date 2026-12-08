# Application flows

These diagrams trace the implemented Workbench, API, persistence, and queued
execution paths. They complement the user procedures without repeating
feature-specific validation or simulation details; see the
[User Guide](../README.md#user-guide) and [Features](../README.md#features)
for those details. For the registered endpoint inventory, see
[Routes and controllers](../reference/routes-and-controllers.md); for stored
tables and relationships, see [Data models](../reference/data-models.md).

## Dashboard rendering

`GET /` redirects to `/workbench`. The dashboard route dispatches directly to
`DashboardController::index()`, which returns the `workbench.index` Blade
view. This path does not use an Action, repository, or database query.

```mermaid
sequenceDiagram
    actor Browser
    participant Routes as Web routes
    participant Controller as DashboardController
    participant Blade as workbench.index
    Browser->>Routes: GET /
    Routes-->>Browser: Redirect /workbench
    Browser->>Routes: GET /workbench
    Routes->>Controller: index()
    Controller->>Blade: view(...)
    Blade-->>Browser: Rendered page
```

Implementation: [`routes/web.php`](../../laravel/routes/web.php),
[`Dashboard/routes.php`](../../laravel/app/Feature/Dashboard/routes.php), and
[`DashboardController`](../../laravel/app/Feature/Dashboard/Controller/DashboardController.php).

## Market metadata and price CRUD

Market Pairs, Market Types, Timeframes, and Market Prices use Laravel resource
routes under `/workbench`. Their controllers receive validated FormRequests
where an operation accepts user input, call a feature Action, and return a
view or redirect. The Action invokes its feature Repository for database
operations. List and form-page Actions may gather related records for view
models.

```mermaid
sequenceDiagram
    actor Browser
    participant Route as Feature resource route
    participant Request as FormRequest
    participant Controller
    participant Action
    participant Repository
    participant Eloquent as Eloquent model
    participant DB as Database
    Browser->>Route: GET/POST/PUT/PATCH/DELETE /workbench/{resource}
    Route->>Request: Resolve and validate (for write/filter requests)
    Request-->>Controller: Validated input
    Controller->>Action: execute(...)
    Action->>Repository: Read/write operation
    Repository->>Eloquent: Eloquent query or mutation
    Eloquent->>DB: SQL operation
    DB-->>Eloquent: Records / mutation result
    Eloquent-->>Repository: Model(s)
    Repository-->>Action: Result
    Action-->>Controller: Result / view data
    Controller-->>Browser: Blade response or redirect
```

Market-price CRUD is registered by
[`MarketPrice/routes.php`](../../laravel/app/Feature/MarketPrice/routes.php) and
implemented through [`MarketPriceController`](../../laravel/app/Feature/MarketPrice/Controller/MarketPriceController.php),
Actions, and [`MarketPriceRepository`](../../laravel/app/Feature/MarketPrice/Repository/MarketPriceRepository.php).
Market-type and timeframe resource routes are registered in
[`MarketTypes/routes.php`](../../laravel/app/Feature/MarketTypes/routes.php) and
[`Timeframes/routes.php`](../../laravel/app/Feature/Timeframes/routes.php); pair
routes are in
[`MarketPairs/routes.php`](../../laravel/app/Feature/MarketPairs/routes.php).
Validation details, deletion guards, and exact form behavior are documented in
the [data-management guide](../user-guide/data-management.md). The route
names, methods, and request constraints are indexed in
[Routes and controllers](../reference/routes-and-controllers.md).

## Candle retrieval for exploration and backtests

Market Exploration obtains filtered candles from `MarketPriceRepository` and
maps them to chart values. Backtests use the pair repository to identify the
selected pair and validate that data exists in the requested range. Laravel
sends the pair/timeframe identifiers and execution options to the Rust control
plane, which forwards the request to the backtest service. The service loads
the candles and persists completed results.

```mermaid
flowchart LR
    Explore["Market exploration Action"] --> MPriceRepo["MarketPriceRepository"]
    RunAction["RunSpecificPairBacktestAction"] --> PairRepo["MarketPairRepository"]
    PairRepo --> Pair["Selected MarketPair"]
    PairRepo --> PriceRows["Check matching MarketPrice rows"]
    PriceRows --> Input["NativeEngine JSON config"]
    Input --> Control["Rust control plane"]
    Control --> Process["Rust backtest service"]
    MPriceRepo --> Chart["Chronological candles for chart"]
```

The `MarketPriceRepository::candlesBetween()` query is used by exploration;
pair-backtest selection and warm-up loading are implemented in
[`MarketPairRepository`](../../laravel/app/Feature/MarketPairs/Repository/MarketPairRepository.php).
The exact date and execution semantics are in the
[backtest-engine feature page](../features/backtest-engine.md); the market
price and pair table definitions are in
[Data models](../reference/data-models.md).

## Single-pair backtest

The Workbench `POST /workbench/tests` path validates a
`RunWorkbenchBacktestRequest`. For a specific-pair run, the controller calls
`InitiateMarketTypeBacktestAction::executeSinglePair()`. The Action verifies
that the selected pair has candles in the requested interval, creates a
persisted parent run and exactly one pair-run row, and dispatches the same
`RunMarketTypeBacktestPairJob` used by market-type runs. The job reloads the
saved configuration and invokes `RunConfiguredPairBacktestAction`; the Rust
backtest service loads market data and stores result rows in the normalized
summary, order, fill, observation, decision, trade-cost, and cash-flow tables.

```mermaid
sequenceDiagram
    actor Browser
    participant Request as RunWorkbenchBacktestRequest
    participant Controller as BacktestController
    participant Initiate as InitiateMarketTypeBacktestAction
    participant Run as RunMarketTypeBacktestPairJob
    participant Control as Rust control plane
    participant Service as Rust backtest service
    participant DB as Backtest run tables
    Browser->>Request: POST /workbench/tests
    Request-->>Controller: Validated input
    Controller->>Initiate: executeSinglePair(validated)
    Initiate->>DB: Save parent run + one pending pair-run
    Initiate-->>Controller: Run ID
    Controller-->>Browser: Redirect to persisted run page
    Run->>DB: Load pair-run and saved configuration
    Run->>Control: Execute database-backed backtest
    Control->>Service: Forward command and config
    Service->>DB: Load candles and persist normalized result rows
```

The persisted pair-result and overall evaluation routes use the same records
as multi-pair runs. The API endpoint
`POST /api/engine/specific-pair-test` uses a separate
`RunSpecificPairTestRequest` and returns the versioned JSON response from the
Rust backtest service through the control plane. It remains synchronous and
does not create a Workbench run record. The queued pair job uses the same
engine adapter with a pair-run ID so the Rust service can persist normalized
result rows. Evaluation services rebuild temporary result values from those
tables when required; pair-run result JSON is not stored.
See [`BacktestController`](../../laravel/app/Feature/Backtest/Controller/BacktestController.php),
[`EvaluationController`](../../laravel/app/Feature/Evaluation/Controller/EvaluationController.php),
and [`RunSpecificPairBacktestAction`](../../laravel/app/Feature/Backtest/Action/RunSpecificPairBacktestAction.php).
The API payload, legacy session-result shape, persisted run shape, and analysis
outputs are summarized in
[Metrics and results](../reference/metrics-and-results.md); route and
validation details are in
[Routes and controllers](../reference/routes-and-controllers.md).

## Market-type queued backtest

The market-type Workbench branch creates a persisted parent run and eligible
pair-run rows inside a transaction, then dispatches a job for each row using
the configured Laravel queue. A pair job reloads the saved configuration,
invokes the configured pair Action, and records the result. The result
recording Action updates parent completion only when every pair row has a
terminal state. An empty eligible set is completed without dispatching jobs.
The persisted tables are documented in
[Data models](../reference/data-models.md); route names and queued-run
endpoints are listed in
[Routes and controllers](../reference/routes-and-controllers.md).

```mermaid
sequenceDiagram
    actor Browser
    participant Controller
    participant Initiate as InitiateMarketTypeBacktestAction
    participant DB as Database
    participant Queue
    participant Job as RunMarketTypeBacktestPairJob
    participant PairAction as RunConfiguredPairBacktestAction
    participant Record as RecordMarketTypeBacktestPairResultAction
    Browser->>Controller: POST /workbench/tests (test_type=market_type)
    Controller->>Initiate: execute(validated input)
    Initiate->>Initiate: Reject sync queue driver
    Initiate->>DB: Transaction: create parent + eligible pair rows
    DB-->>Initiate: Run ID and pair-run IDs
    loop Each pending pair run
        Initiate->>Queue: Dispatch pair job
    end
    Initiate-->>Controller: Reload parent run
    Controller-->>Browser: Redirect to run page
    Queue->>Job: Handle pair-run ID
    Job->>DB: Reload run configuration and mark pair running
    Job->>PairAction: Execute configured pair
    PairAction-->>Job: Serialized pair result
    Job->>Record: Record success (or failure callback)
    Record->>DB: Transaction: save pair result and update parent status
```

Laravel worker concurrency determines whether different pair jobs overlap.
The application serializes candles within a pair; market-type result
aggregation is a later read/analysis operation. Retry, lock, completion, and
failure behavior are described in the
[concurrency feature page](../features/concurrency.md).

## Data ingestion entry points

The DataImport web controller routes manual receiver-session actions to
Actions. The push API validates a bearer-authenticated session and candle
payload, then writes normalized candles through `MarketPriceRepository`.
Nikaido does not fetch from external providers; sending clients retrieve and
normalize source data before posting. Refer to
[data ingestion and validation](../features/data-ingestion-and-validation.md)
for source-specific behavior, and
[Routes and controllers](../reference/routes-and-controllers.md) for the
registered ingestion endpoints and middleware.
