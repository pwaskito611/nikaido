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
│   ├── events-runner/{Data,Process,tests}/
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
runtime.
`modules/events-runner/` remains a focused reusable strategy-event process;
the backtest runtime invokes the built-in strategy directly while maintaining
its order lifecycle. `modules/evaluation/` currently owns the native Monte
Carlo calculation; broader evaluation workflows remain in Laravel.

`api/` owns the thin versioned request envelope and module dispatcher.
`modules/<feature>/Action/` provides module entry points; Actions orchestrate
the feature's existing processes. The API currently routes single-pair
backtest execution and Monte Carlo evaluation.
`platform/ffi/` owns the C-compatible boundary declarations, the remaining
compatibility operations, preload integration, and ABI-level tests.
`cmake/` contains shared native build configuration.
Shared numerical primitives live under `shared/`; the built-in strategy remains
independent of Laravel in `src/`. Backtest database access belongs in the
module's repository and uses the resolved connection options supplied at the
boundary. Repositories load data in bulk before the event loop; Native code
must not call Laravel, PHP, or HTTP services during execution.

`modules/backtest/Repository/BacktestDataRepository` provides ORM queries for
market-pair contract data, up to 200 warm-up candles, the selected candle
range, and eligible cash flows. The Laravel adapter sends the resolved MySQL
connection, pair/timeframe IDs, date range, and execution config in one FFI
request. Native loads the snapshot and completes the simulation without further
PHP communication. The returned C ABI still transfers candle, decision, order,
fill, cash-flow, and summary arrays to PHP; Native result persistence and a
summary-only return contract remain incomplete.

## Build and tests

Run the C++23 build and native tests from the repository root:

```sh
cmake -S native -B native/build-clang23 -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++-23
cmake --build native/build-clang23 --parallel
ctest --test-dir native/build-clang23 --output-on-failure
```

The normal project setup builds and validates the library before migrating the
database:

```sh
php artisan nikaido:setup
```

This command requires CMake, Clang 23 or newer, and PHP's FFI extension. It
creates `.env` from `.env.example` when needed, creates the configured SQLite
file when applicable, generates an application key if missing, builds and
loads the native library, then runs Laravel migrations with `--force`.

The build writes
`native/output/libnikaido_backtest_engine.so` and generates
`native/output/nikaido_native_ffi.h`. Build outputs are ignored by Git and
must be built for the target operating system and CPU. Do not copy a binary
built on a different deployment image. Override the compiler with
`NIKAIDO_CXX_COMPILER` and the library location with `NIKAIDO_NATIVE_LIBRARY`.
The generated FFI header embeds that library path.

The built-in single-pair backtest path requires the native runtime and does not
fall back to PHP execution. Run `php artisan nikaido:setup` again after changing
native sources or building for a different deployment image.

ABI version 33 adds a database-backed backtest operation to the versioned
binary request envelope:

```c
int32_t nikaido_execute(const NkbApiRequest* request,
                        NkbApiResponse* response);
```

`NkbApiRequest` carries the protocol version, module and operation identifiers,
and the exact size of a typed input record. `NkbApiResponse` points to a
caller-owned typed output record and its capacity. All referenced buffers remain
owned by the caller and must remain valid until the synchronous call returns.
No callbacks or PHP communication occur during execution. Module and operation
identifiers currently route `backtest/run` to `BacktestAction` and
`evaluation/run` to `EvaluationAction`.

The backtest action receives complete candle/configuration/cash-flow buffers
and capacity-sized output arrays. The runtime generates seven intrabar
decisions per candle using the built-in strategy, simulates entries, positions,
exits, partial fills, margin, slippage, trade costs, cash flows, and capital in
C++, and returns typed decision/order/fill/cash-flow rows plus summary totals
and counts. The Monte Carlo action likewise receives bulk trade arrays and
returns a caller-sized result array. Results are typed binary records, not JSON.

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

The single-pair backtest Action now uses only `nikaido_execute` for execution;
the PHP adapter performs no per-event FFI calls. Other native consumers still
use existing utility ABI functions for their separate workflows.

The runtime currently supports the built-in strategy only. It does not accept
custom strategy decisions or limit-entry intents, or serialize the Laravel
result object. Cash-flow input follows the existing eligibility rule for
confirmed/paid dividend adjustments. Random slippage is deterministic for a
given seed but uses a native xorshift stream, not PHP's `Randomizer` sequence.
Schedule times/weekdays use the supplied timestamp's wall-clock fields; the
timestamp-microsecond field is used for date bounds and cash-flow ordering.

The FFI adapter first tries `FFI::cdef()` and uses the named preloaded scope if
the active PHP SAPI restricts dynamic FFI declarations. `native/platform/ffi/preload.php`
registers the generated scope and preloads the adapter class. The
`php artisan serve` command passes the required preload settings to its PHP
server process automatically. For PHP-FPM, configure these system-level
directives and restart FPM:

```ini
ffi.enable=preload
opcache.preload=/absolute/path/to/nikaido/native/platform/ffi/preload.php
```

Use the absolute path printed by `php artisan nikaido:setup`. If PHP-FPM runs
as root, also set `opcache.preload_user` to the FPM pool user. As a broader
alternative, trusted development and FPM runtimes may set `ffi.enable=true`;
do not enable that where untrusted PHP code can execute.

The Monte Carlo native path uses `std::mt19937` with a fixed, explicit
bounded-integer mapping. Seeded native results are repeatable, but are not
expected to match PHP's `Randomizer` sequence. C++ code uses free functions,
explicit data, and C-compatible values at the FFI boundary. `cpp-linq` is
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
