# Evaluation module

Evaluation calculations that are independent of persistence and HTTP belong
here, organized into their own `Data`, `Domain`, and `Process` layers when
those responsibilities become necessary.

The Monte Carlo calculation is implemented in
[`Process/MonteCarlo.cpp`](./Process/MonteCarlo.cpp). Its C ABI wrapper remains
in `platform/ffi/`; this module owns input validation, seeded sampling, equity
projection, and drawdown calculation.

Persisted pair-run results are loaded by
[`Repository/EvaluationResultRepository.cpp`](./Repository/EvaluationResultRepository.cpp).
The database-backed evaluation API accepts a run ID and an optional pair-run
ID; it only selects succeeded pair rows from completed runs. It reads the
persisted JSON column in C++ and serializes the selected records into the
evaluation API response. The persisted pair and overall evaluation actions now
use this API instead of loading pair-run histories through Laravel queries.
For an overall market-type evaluation, Laravel sends the completed run ID and
its bounded configuration metadata. Native evaluation queries successful
pair-run JSON, combines orders, applies shared or separate capital
synchronization (including fills, costs, cash flows, and portfolio rejections),
and calculates the overall performance metrics. Overall page queries remove
per-candle decision history in SQL before loading pair results; per-pair detail
pages retain the full decision history. Laravel no longer receives the
individual pair result records or performs the overall combination.
The repository checks the projected overall JSON size in batches before
loading result blobs and rejects overall pages above 16 MiB with a workload
limit response, avoiding an unbounded allocation in the native process.
Per-pair detail pages retain their existing full-result behavior. Native
backtest and Monte Carlo operations have no fixed workload-count caps;
practical capacity depends on available memory and representable input/output
sizes. Shared-capital
allocation reuses per-order scratch storage across timestamps, and stress-only
overall aggregation skips decision sorting and ordinary performance metrics.
The aggregation lives in
[`Process/OverallEvaluation.cpp`](./Process/OverallEvaluation.cpp) and is
exposed as the persisted-overall evaluation API operation.

Persisted pair and overall result pages now use one key-based page operation.
Laravel sends run/pair-run IDs and the requested page. Native code performs
overall aggregation when needed, calculates the overview, capital-curve and
performance summaries, and returns at most 10 order rows per page. Pair pages
also return bounded rejected-order and decision rows; overall pages omit
per-candle decisions to reduce memory use and disable cluster selection.
Capital-curve coordinates are downsampled to at most 50 points. The response
excludes complete histories; the native CLI grows its private response buffer
as needed. Keep OS-level memory limits on
automated test commands, not on the manually launched web server. The page calculation is in
[`Process/PersistedEvaluationPage.cpp`](./Process/PersistedEvaluationPage.cpp)
and is exposed through `NKB_API_OPERATION_LOAD_PERSISTED_EVALUATION_PAGE`.
PHP maps the bounded rows into the existing presentation DTOs and renders
native summaries. Session-only result pages use in-memory native API
operations. Laravel sends the session result JSON and requested page/cluster
options; native code calculates the bounded page, summaries, and performance
metrics without database access. Session fluctuation and spread stress are
likewise calculated by native operations, while PHP handles request validation
and maps native responses into presentation DTOs. These operations are exposed
through `NKB_API_OPERATION_BUILD_SESSION_EVALUATION_PAGE`,
`NKB_API_OPERATION_CALCULATE_SESSION_STRESS_METRICS`, and
`NKB_API_OPERATION_CALCULATE_SESSION_SPREAD_STRESS`.

For a persisted pair evaluation, Laravel sends the run and pair-run IDs to the
native evaluation API; C++ queries the pair-run result JSON and calculates
profit factor and realized drawdown in
[`Process/PerformanceMetrics.cpp`](./Process/PerformanceMetrics.cpp).
For persisted pair Monte Carlo, Laravel sends only those IDs and simulation
options. C++ loads closed trades, runs the seeded simulations, and calculates
the summary metrics and histograms. Laravel maps the native response into the
existing presentation DTOs; it does not build the simulation trade list or
aggregate the distributions. Persisted pair and overall fluctuation stress
metrics also run in native code from the run ID, optional pair-run ID, stress
parameter, and (for overall runs) bounded run metadata. Persisted spread stress
uses the same key/configuration-based path and calculates observed or synthetic
spread ranges, incremental costs, stop-loss effects, and per-order details in
C++. Laravel maps the returned metrics and trade details into the existing
presentation DTOs without iterating over persisted orders to calculate stress.
The spread response buffer grows and retries when the initial capacity is
insufficient, without truncating trade details.
Persisted overall Monte Carlo sends the overall run key, simulation settings,
run configuration, and market-type name in one native call. C++ loads the
successful pair results, reuses the overall shared/separate-capital
combination, then samples its resulting closed orders and returns only the
distributions, summary statistics, and histograms required by the page. The
pair-run Monte Carlo API and behavior are unchanged.
Persisted pair Monte Carlo and requested fluctuation/spread stress workflows
remain separate native operations because they run only when requested. The
persisted result-page operation itself does not send complete order or
decision histories to PHP.
