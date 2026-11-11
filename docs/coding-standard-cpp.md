# C++ Coding Standards

These standards apply to C++ code under `src/` and `native/`. Native code uses
C++23 and is built with Clang 23 or newer. Prefer explicit, readable free
functions and data-oriented transformations over object hierarchies or hidden
state.

## 1. Responsibilities and boundaries

- Laravel owns HTTP handling, request validation, queues, and application
  orchestration. It passes resolved database connection settings and the
  backtest configuration across the native boundary when Native must load
  persisted market data.
- C++ database access belongs in a feature `Repository`; use the configured
  database client and bulk queries before execution. Never query per candle,
  order, or fill, and never depend on Laravel, PHP objects, or HTTP services.
- The standalone engine owns the C ABI boundary and translates native results
  into the versioned JSON CLI contract. PHP owns orchestration and application
  contracts, not execution-sized market-data snapshots or simulation state.
- Strategy algorithms and their C++ domain types belong under `src/`, with
  `src/main.cpp` as the strategy entry point. Native feature computations
  belong under `native/modules/`; the `native/platform/ffi/` layer owns the
  shared C ABI used internally by the standalone engine, not strategy
  decisions. Do not retain a parallel PHP strategy implementation.
- Native may load required market and auxiliary data from the database during
  one-shot initialization when bulk transfer through PHP is the less efficient
  option. Database access must finish before the execution loop begins.
- Organize native code feature-first, with layers inside each feature:

  ```text
  native/
  ├── CMakeLists.txt
  ├── api/{include,src,tests}/
  ├── cmake/
  ├── platform/ffi/{include,src,tests}/
  ├── shared/numerical/
  ├── third-party/
  ├── modules/
  │   ├── backtest/{Data,Domain,Process,tests}/
  │   ├── events-runner/{Data,Process,tests}/
  │   └── evaluation/{Data,Process,tests}/
  ```

- `modules/<feature>/` owns that feature's data, domain rules, processes, and
  focused tests. Add a layer only when it represents a real responsibility.
- `api/` owns the versioned C ABI request envelope and a small module
  dispatcher. Keep module routing there and place operation orchestration in
  the owning module's Action.
- `platform/ffi/` owns C-compatible declarations and ABI-level tests. Keep
  feature algorithms in their owning module rather than accumulating them in
  the boundary layer.
- ABI wrapper functions must not implement backtest/evaluation calculations.
  Keep wrappers limited to pointer/shape checks, conversion where required,
  and forwarding to the owning module. Module processes may use the shared
  ABI data structs as boundary inputs until an internal domain representation
  is warranted; do not duplicate wire structs without a concrete need.
- `shared/` is for small, stable primitives used by multiple native modules;
  it must not become a general dumping ground.
- `native/CMakeLists.txt` is the native build entry point; shared build
  settings belong in `native/cmake/`. Keep generated libraries and build
  directories out of source control.

## 2. Style and structure

- Use free functions grouped in a descriptive `nikaido::strategy`,
  `nikaido::backtest`, or `nikaido::native` namespace.
- Prefer plain data structures, fixed-width integer types, `std::span`, and
  explicit input/output parameters.
- Use data-oriented design: keep state in explicit data structures and make
  transformations between input, intermediate, and output data visible.
  Avoid object hierarchies, hidden mutation, and abstractions that obscure the
  backtest event flow.
- Keep functions focused on one calculation or transformation. Make ordering,
  rounding, and state updates apparent in the code.
- Prefer named intermediate values and small, traceable steps over dense
  expressions or long chains whose evaluation order and intermediate
  allocations are hard to inspect.
- Use `const` by default, value semantics for small domain values, and smart
  pointers only when dynamic ownership is required.
- Avoid global mutable state, implicit singletons, macros outside ABI/platform
  needs, and unnecessary class abstractions.
- Use `snake_case` for functions and variables, `PascalCase` for types, and
  `UPPER_SNAKE_CASE` for C ABI constants.
- Include the standard-library headers that declare used symbols. Do not rely
  on transitive includes.
- Do not add comments that only restate the code. Document non-obvious domain
  constraints, wire-format rules, and numerical behavior.

## 3. Exact-inspired C++ types and query libraries

`pandu/exact` is a PHP library and cannot be used directly by the C++ targets.
Do not add it, its PHP runtime, or a duplicate implementation of its APIs as a
native dependency. In C++, use the standard-library equivalents below where
they make domain intent easier to understand. This is an Exact-first
*developer-experience* guideline, not a requirement to wrap standard types or
use a particular library in every module.

| Exact concept | Preferred C++ facility | Guidance |
|---|---|---|
| `Option<T>` | `std::optional<T>` | Use `std::nullopt` for absence. In C++23, use monadic `and_then`, `transform`, and `or_else` when they make a short operation clearer; use explicit branches when they improve tracing. |
| `Either` / `Result` | `std::expected<T, E>` | Use `std::expected` for a value-or-error result. For symmetric alternatives, use `std::variant<L, R>` and visit explicitly. |
| `Validated` | `std::expected<T, std::vector<E>>` plus focused helpers | Accumulate independent validation errors explicitly; do not disguise validation as exceptions or silently keep only the first error. |
| `Tuple` / `Pair` | `std::tuple`, `std::pair`, structured bindings | Prefer named structs when the values have domain meaning or cross function boundaries. |
| `Variant` / matcher | `std::variant`, `std::visit` | Use an explicit overloaded visitor or exhaustive `std::visit` for closed alternatives. |
| `Vec<T>` / `Deque<T>` | `std::vector<T>`, `std::deque<T>` | Use mutable standard containers for owned input/output buffers. Do not introduce persistent-container dependencies without a measured need. |
| `Range` / `LazySeq` | `std::ranges`, `std::views`, `std::generator` | Prefer standard ranges and views for lazy transformations; use `std::generator` for a readable pull-based stream when supported by the selected standard library. |
| LINQ-style query | `cpp-linq` | Use the vendored project dependency for clear query expressions where it improves readability. Do not duplicate its query operators with a second bespoke query layer. |

Implementation rules:

- Prefer readable value types and standard-library facilities on cold paths
  such as configuration validation, repository result handling, and boundary
  conversion. Keep the mapping to Exact concepts explicit in code and tests;
  do not introduce a general compatibility layer.
- In hot paths such as candle/event iteration, prefer straightforward loops
  and contiguous storage. Use ranges or `cpp-linq` only when they clarify the
  operation without obscuring state transitions or adding material
  allocations. For a hot-path abstraction with a measurable cost, retain it
  only when a representative benchmark shows the performance impact is
  acceptable.
- The engine targets C++23. Prefer `std::optional`, `std::expected`,
  `std::ranges`/`std::views`, and `std::generator` over third-party
  replacements when the selected compiler **and standard library** support the
  needed API. Verify library support in the build rather than inferring it
  from the compiler version alone.
- `std::optional` monadic operations are C++23. Use them only when the
  configured standard library implements them; otherwise use a small explicit
  branch rather than adding a compatibility layer for one call site.
- `std::generator` is C++23, but implementation availability varies. Check
  support before adopting it; a range/view, callback, or explicit vector may
  be clearer and more portable for that operation.
- `tl::optional` and `tl::expected` are compatibility options only when a
  required target cannot provide the corresponding standard type. Do not mix
  `tl::*` and `std::*` versions in one API or add/download the dependency
  without an actual compatibility requirement.
- Use `range-v3` only when the standard ranges do not provide a needed,
  well-defined capability. Do not add it merely to replace standard views or
  `cpp-linq`.
- `cpp-linq` is vendored under `native/third-party/`. Use it for query
  composition when that makes intent clearer, but keep important order,
  mutation, error handling, and expensive computations in named free functions
  rather than hiding them in a long pipeline.
- `cpp-linq` is a C++ query-composition aid, not the C++ implementation of
  `pandu/exact`. Keep it primarily on cold-path transformations; do not use it
  to conceal mutable simulation state or to create intermediate copies in a
  hot loop.
- Do not add or download every listed library preemptively. Keep the native
  dependency set limited to libraries used by a concrete operation.
- Avoid duplicating large input ranges into intermediate containers unless
  ownership, reuse, or algorithm requirements justify materialization.
  Document or name the materialization step so memory cost is traceable.
- Prefer explicit loops over a query pipeline when the loop's state changes,
  early exits, validation failures, or ordering are central to understanding
  the algorithm.

## 4. Domain types and numerical rules

- Use domain-specific types to prevent mixing prices, quantities, and money.
- Financial values use signed fixed-point `int64_t` with an explicit scale;
  never pass binary floating-point values through the backtest computation
  path.
- The current fixed-point scale is `1e8` for price, quantity, and money.
- When quantization is required, use half-away-from-zero rounding. Do not round
  intermediate values unless the domain operation requires quantization.
- Check overflow and invalid divisors explicitly and return a typed error.
  Never silently wrap, saturate, or substitute a success-shaped value.
- Convert to floating point only at existing presentation or persistence
  boundaries that require it.
- Test positive and negative halfway cases, scale boundaries, maximum and
  minimum representable values, invalid input, and overflow.

## 5. C ABI

- Export only `extern "C"` functions with C-compatible arguments and return
  values. Do not expose C++ classes, STL containers, exceptions, references,
  `bool`, or ownership-transferring pointers across the ABI.
- Version API changes and keep declarations synchronized in the public header
  and native callers.
- The native engine owns input and output buffers. ABI functions may borrow
  them only for the duration of a call and must validate pointers, lengths,
  capacities, and numeric values before use.
- Return explicit status codes for expected failures. Catch exceptions at the
  exported boundary, translate them to an error status, and never allow a C++
  exception to cross into PHP.
- Keep the ABI deterministic and independent of compiler-specific layout
  wherever practical. Add layout/version checks when a struct is shared.
- Keep batching and allocation limits explicit to avoid unbounded allocations.

## 6. Algorithms and state

- Implement algorithms as pure functions when possible. Pass changing
  simulation state explicitly and keep each event's state transitions in an
  evident order.
- Separate data loading and validation from computation. Native code should
  receive validated, self-contained inputs.
- Preserve existing backtest semantics deliberately: event ordering, warmup
  data, execution schedule, order lifecycle, partial fills, cash flows, fees,
  slippage, and strategy state are all part of the behavior contract.
- Make randomness explicit: accept a seed, define the generator and sampling
  mapping, and test reproducibility.
- Do not port only a hot calculation while leaving a second implementation
  silently authoritative. Define which layer owns each algorithm and maintain
  parity tests during migration.

## 7. Errors and validation

- Validate public ABI inputs before computation, including enum ranges,
  lengths, capacities, required pointers, and finite/range constraints.
- Return a distinct status for invalid arguments, invalid values, overflow,
  insufficient output capacity, and internal failures where the ABI supports
  it.
- Use `std::expected<T, E>` for internal operations that can fail normally.
- Do not use broad catch-and-ignore handlers, silent defaults, or empty
  success results after errors.

## 8. Build and tests

- Build with C++23 and the project's configured Clang compiler. Keep warning
  flags enabled and resolve warnings introduced by changed code.
- Add native unit tests for domain rules and edge cases, not only happy paths.
- Add PHP/native contract tests for JSON CLI validation and conversion to
  persisted result shapes.
- Add parity fixtures comparing native output with established backtest
  behavior before removing or bypassing the PHP implementation.
- Run the targeted native build and CTest suite after native changes. Run
  Laravel tests when adapters, persisted shapes, or orchestration change.
- Update this document and the native module README when the ABI, numerical
  rules, directory structure, or build workflow changes.
