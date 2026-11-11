# Native C++ modules

The native code uses feature-first slicing, with layers inside each feature:

```text
native/
├── CMakeLists.txt
├── api/
│   ├── include/nikaido/
│   ├── src/
│   └── tests/
├── cmake/
├── platform/
│   └── ffi/{include,src,tests}/
├── shared/
│   └── numerical/
├── modules/
│   ├── backtest/{Action,Data,Domain,Process,tests}/
│   └── evaluation/{Action,Data,Process,tests}/
└── third-party/
```

Feature modules add `Data`, `Domain`, `Process`, and `tests` layers only when
each layer has a concrete responsibility. The current backtest module has
domain types, focused processes, and tests; its boundary data types remain
defined in the shared C ABI header. `modules/backtest/` contains native
backtest computations such as entry sizing and fill accounting,
initial-margin checks, exit resolution, intrabar construction, fill arithmetic,
transaction costs, and portfolio event ordering. The backtest module also
calculates traded-volume capacity and rejects invalid or tick-volume liquidity
inputs. Dynamic-slippage calculation validates source candle range, traded
volume, and executable quote spread. Random-slippage sampling, configured
direction selection, and price application run in the native execution loop.
Native code calculates gross realized P&L, exit-fill net P&L and close-price
accounting, cash-flow eligibility and signed amounts, and FIFO entry
notional-days using the shared 1e-8 fixed-point scale where applicable. It also
applies capital adjustments for cash flows, entry costs, and exit P&L using
fixed-point money.
Per-component trade-cost totals are accumulated in the same fixed-point
representation. Order state, fill orchestration, capital, cash-flow history,
cost totals, and the complete event loop are owned by the one-shot backtest
runtime. `modules/evaluation/` owns persisted-result evaluation, Monte Carlo,
performance metrics, and stress calculations. Persisted result JSON is parsed
with pinned simdjson; transformations that need mutable JSON continue using
the existing evaluation value model.

`api/` owns the thin versioned request envelope and module dispatcher.
`modules/<feature>/Action/` provides module entry points; Actions orchestrate
the feature's existing processes. The API routes backtest and evaluation
operations used by the standalone engine.
`platform/ffi/` owns the C-compatible ABI declarations and ABI-level tests.
`cmake/` contains shared native build configuration.
Shared numerical primitives live under `shared/`; the built-in strategy remains
independent of Laravel in `src/`. Backtest database access belongs in the
module's repository and uses the resolved connection options supplied at the
boundary. Repositories load data in bulk before the event loop; Native code
must not call Laravel, PHP, or HTTP services during execution.

`modules/backtest/Repository/BacktestDataRepository` provides ORM queries for
market-pair contract data, up to 200 warm-up candles, the selected candle
range, and eligible cash flows. Laravel starts `native/output/nikaido-engine`
as a child process and passes a private JSON configuration file. For
database-backed operations, Laravel passes its resolved connection through
that mode-0600 file; the engine loads data and executes native actions, then
returns a versioned JSON response. A queued market-type run includes its
pair-run ID; native code stores the result JSON and updates the run records.
Non-persisted runs return the same serialized result payload directly to the
API. Laravel does not use the PHP FFI extension.

## Build and tests

Run the C++23 build and native tests from the repository root:

```sh
cmake -S native -B native/build-clang23 -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++-23
cmake --build native/build-clang23 --parallel 2
ctest --test-dir native/build-clang23 --output-on-failure
```

The normal project setup builds and validates the engine before migrating the
database:

```sh
php artisan nikaido:setup
```

`nikaido:build` requires CMake and Clang 23 or newer. Setup creates `.env` from
`.env.example` when needed, creates the configured SQLite
file when applicable, generates an application key if missing, builds and tests
the native engine using at most two parallel compile jobs, then runs Laravel
migrations with `--force`.

CMake fetches simdjson v3.12.3 for parsing persisted evaluation-result JSON.

The build writes `native/output/nikaido-engine`,
`native/output/libnikaido_backtest_engine.so`, and
`native/output/libnikaido_strategy_builtin.so`. Build outputs are ignored by
Git and must be built for the target operating system and CPU. Do not copy a
binary built on a different deployment image. Override the compiler with
`NIKAIDO_CXX_COMPILER`; configure the executable and plugin paths with
`NIKAIDO_NATIVE_ENGINE` and `NIKAIDO_STRATEGY_LIBRARY`.

The engine accepts the `backtest` and `evaluation` commands with configuration
schema version 1. Each command receives `--key <key> --config <file>`. The
selected strategy is loaded through the
versioned strategy-plugin ABI; `NIKAIDO_STRATEGY_LIBRARY` can select another
compatible plugin without rebuilding the engine. The built-in backtest path
does not fall back to PHP execution. Run `php artisan nikaido:build` after
changing native sources or building for a different deployment image.

API version 3 provides the database-backed backtest and evaluation operations
in the versioned internal C API request envelope:
binary request envelope:

```c
int32_t nikaido_execute(const NkbApiRequest* request,
                        NkbApiResponse* response);
```

`NkbApiRequest` carries the protocol version, module and operation identifiers,
and the exact size of a typed input record. `NkbApiResponse` points to a
caller-owned typed output record and its capacity. All referenced buffers remain
owned by the caller and must remain valid until the synchronous call returns.
No callbacks or PHP communication occur during execution. The CLI exposes the
JSON contract to PHP and invokes this C API internally. Each module and
operation pair routes to its own Action use case; `backtest/run` is handled by
`RunBacktestAction`, the database-backed backtest operation by
`RunDatabaseBacktestAction`, and `evaluation/run` by `RunMonteCarloAction`.

The backtest action receives database identifiers, execution configuration,
and capacity-sized output arrays. The runtime loads the candle/cash-flow
snapshot and generates seven intrabar
decisions per candle using the built-in strategy, simulates entries, positions,
exits, partial fills, margin, slippage, trade costs, cash flows, and capital in
C++, and returns typed decision/order/fill/cash-flow rows plus summary totals
and counts. The Monte Carlo action likewise receives bulk trade arrays and
returns a caller-sized result array. The internal C API uses typed binary records; the CLI serializes its result as
versioned JSON.

Decision capacity is `7 * candle_count`, order capacity must cover
`candle_count`, and fill capacity must cover `2 * candle_count` when partial
fills are disabled or `14 * candle_count` when they are enabled. Cash-flow
output capacity must cover the input cash-flow count. Decision rows include an
`is_active` flag and any excursion updates for that event. Cost-component
arrays use this order: commission, exchange fee, clearing fee, regulatory fee,
transaction tax, borrow fee, and financing fee. Runtime enum values are
declared in `nikaido_native.h`.
The active schedule gates new entries, while existing orders continue to be
filled and closed outside that schedule.

Backtest and evaluation CLI actions use `nikaido_execute` internally; PHP
communicates only with the native executable through JSON and Symfony Process.

The engine loads the built-in strategy plugin by default and can load another
ABI-compatible C++ plugin through `NIKAIDO_STRATEGY_LIBRARY`; the Workbench
does not provide a per-run strategy selector. The plugin ABI returns signal,
stop, target, and quantity decisions, but does not currently include
limit-entry intents. The engine serializes its native result contract rather
than a Laravel result object. Cash-flow input follows the existing
eligibility rule for confirmed/paid dividend adjustments. Random slippage is
deterministic for a given seed but uses a native xorshift stream, not PHP's
`Randomizer` sequence.
Schedule times/weekdays use the supplied timestamp's wall-clock fields; the
timestamp-microsecond field is used for date bounds and cash-flow ordering.

The Monte Carlo native path uses `std::mt19937` with a fixed, explicit
bounded-integer mapping. Seeded native results are repeatable, but are not
expected to match PHP's `Randomizer` sequence. C++ code uses free functions,
explicit data, and C-compatible values at the C ABI boundary. `cpp-linq` is
used for index projection in the native portfolio event ordering kernel; its
source revision and license are recorded in
[`third-party/README.md`](./third-party/README.md).

The fixed-point primitive is in
[`shared/numerical/fixed_point.hpp`](./shared/numerical/fixed_point.hpp).
Prices, quantities, and money use distinct C++ types with eight fractional
digits (`1e8` scale). Decimal input is rounded half away from zero when it has
more than eight fractional digits; arithmetic reports overflow and
division-by-zero explicitly. The primitive is groundwork for the C++ backtest
port and is not yet used by the existing PHP simulation path.
