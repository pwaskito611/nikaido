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
its bounded configuration metadata. Native evaluation queries the successful
pair-run JSON, combines decisions and orders, applies shared or separate
capital synchronization (including fills, costs, cash flows, and portfolio
rejections), and calculates the overall performance metrics. The response
contains the aggregated result and view metrics; Laravel no longer receives
the individual pair result records or performs the overall combination.
The repository reads successful results in batches. Manual app requests do not
have a fixed serialized-input byte limit; allocation failures are returned as a
workload-limit status rather than terminating the PHP process.
The aggregation lives in
[`Process/OverallEvaluation.cpp`](./Process/OverallEvaluation.cpp) and is
exposed as the persisted-overall evaluation API operation.

Persisted pair and overall result pages now use one key-based page operation.
Laravel sends run/pair-run IDs, the requested page, and the cluster selection.
Native code performs overall aggregation when needed, calculates the overview,
cluster and capital-curve summaries, evaluated-candle and performance counts,
and returns only up to 10 order, rejected-order, and decision rows for that
page. Capital-curve coordinates are downsampled to at most 50 points. The
response excludes complete histories; the native CLI grows its private
response buffer up to a 512 MiB limit. Keep OS-level memory limits on
automated test commands, not on the manually launched web server. The page calculation is in
[`Process/PersistedEvaluationPage.cpp`](./Process/PersistedEvaluationPage.cpp)
and is exposed through `NKB_API_OPERATION_LOAD_PERSISTED_EVALUATION_PAGE`.
PHP maps the bounded rows into the existing presentation DTOs and renders
native summaries. Session-only result pages retain their PHP analysis path.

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
The spread response has a 32 MiB single-call capacity; an oversized response
returns a workload-limit error rather than truncating details or retrying.
Persisted overall Monte Carlo sends the overall run key, simulation settings,
run configuration, and market-type name in one native call. C++ loads the
successful pair results, reuses the overall shared/separate-capital
combination, then samples its resulting closed orders and returns only the
distributions, summary statistics, and histograms required by the page. The
pair-run Monte Carlo API and behavior are unchanged.
Session-only stress, cluster analysis, and page presentation remain in PHP.
Persisted pair Monte Carlo and requested fluctuation/spread stress workflows
remain separate native operations because they run only when requested. The
persisted result-page operation itself does not send complete order or
decision histories to PHP.
