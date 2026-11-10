# Native C++ modules

The native code uses feature-first slicing, with layers inside each feature:

```text
native/
├── CMakeLists.txt
├── cmake/
├── platform/
│   └── ffi/{include,src,tests}/
├── shared/
│   └── numerical/
├── modules/
│   ├── backtest/{Data,Domain,Process,tests}/
│   ├── events-runner/{Data,Process,tests}/
│   └── evaluation/{Data,Process,tests}/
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
volume, and executable quote spread. Random-slippage uniform/normal transforms
and clipping run natively from uniform draws supplied by Laravel; native code
also applies selected slippage to the reference price.
Native code calculates gross realized P&L, exit-fill net P&L and close-price
accounting, cash-flow eligibility and signed amounts, and FIFO entry
notional-days using the shared 1e-8 fixed-point scale where applicable. It also
applies capital adjustments for cash flows, entry costs, and exit P&L using
fixed-point money.
Per-component trade-cost totals are accumulated in the same fixed-point
representation. FIFO entry-lot consumption returns updated remaining lots to
Laravel after native holding-cost computation.
Order-state transitions, slippage mode/direction selection and seeded random
draw generation, cash-flow history, cost totals, capital-state ownership, and
complete capital simulation still run in Laravel.
`modules/events-runner/` iterates prepared events and carries strategy state;
it is not wired into production because backtest capital changes between
strategy decisions. `modules/evaluation/` currently owns the native Monte
Carlo calculation; broader evaluation workflows remain in Laravel.

`platform/ffi/` owns the versioned C ABI, its adapter, preload integration,
and integration tests. `cmake/` contains shared native build configuration.
Shared numerical primitives live under `shared/`; the built-in strategy remains
independent of Laravel in `src/`. Native code must not load data, access a
database, or make network requests. Laravel prepares complete input snapshots
and translates FFI results into application data.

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

Native kernels are required for backtest computations; there is no PHP
fallback. Run `php artisan nikaido:setup` again after changing native sources
or building for a different deployment image.

`src/main.cpp` handles one event and carries strategy state; it does not
iterate an event stream or simulate orders. The native runner accepts an
execution context for each event, but moving the loop before the order
simulator would size later entries using stale capital. The production PHP
simulation continues to interleave strategy calls with order and capital
updates until that simulation is ported.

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
