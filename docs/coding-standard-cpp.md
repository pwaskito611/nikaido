# C++ Coding Standards

These standards apply to C++ code under `src/` and `native/`. Native code uses
C++23 and is built with Clang 23 or newer. Prefer explicit, readable free
functions and data-oriented transformations over object hierarchies or hidden
state.

## 1. Architecture: request-driven

Native code is a computing program, not a business workflow. It is
**request-driven**: one external request enters, runs through one
fixed lifecycle, and leaves as one response. Every request is independent and
owns its own memory; nothing survives between requests except immutable
process-level configuration.

```mermaid
flowchart TD
    INPUT["External Input<br/>CLI / stdin / IPC"]

    MAIN["MAIN<br/>Request Manager"]

    subgraph KERNEL["KERNEL"]
        PARSE["Input Parser"]
        CONFIG["Memory Config"]
        CONTEXT["Request Context"]
        ARENA["Memory Arena"]
    end

    ROUTER["ROUTER<br/>Route Dispatcher"]

    subgraph ACTIONS["APPLICATION LAYER"]
        ACTION["ACTION<br/>Computation Orchestrator"]
    end

    subgraph DATA["DATA & COMPUTING LAYER"]
        REPO["REPOSITORY<br/>Data Access & Persistence"]
        ENGINE["COMPUTING ENGINE<br/>Numerical / Processing"]
    end

    RESPONSE["RESPONSE<br/>Serialization"]
    CLEANUP["CLEANUP<br/>Resource Release"]
    OUTPUT["External Output<br/>stdout / File"]

    INPUT --> MAIN
    MAIN --> PARSE
    PARSE --> CONFIG
    CONFIG --> CONTEXT
    CONTEXT --> ARENA

    ARENA --> ROUTER
    ROUTER --> ACTION

    ACTION --> REPO
    ACTION --> ENGINE
    REPO --> ACTION
    ENGINE --> ACTION

    ACTION --> RESPONSE
    RESPONSE --> CLEANUP
    CLEANUP --> OUTPUT

    style MAIN fill:#1d4ed8,color:#fff
    style ROUTER fill:#2563eb,color:#fff
    style ACTION fill:#0f766e,color:#fff
    style REPO fill:#15803d,color:#fff
    style ENGINE fill:#b45309,color:#fff
    style CLEANUP fill:#475569,color:#fff
```

### 1.1 Request lifecycle

| # | Stage | Owner | What happens |
|---|---|---|---|
| 1 | Receive | Main | Reads the external input (CLI arguments, stdin, or IPC) and starts the request. |
| 2 | Parse | Kernel / Input Parser | Turns raw input into a typed request envelope. Checks syntax and shape only. |
| 3 | Configure | Kernel / Memory Config | Resolves memory limits, batch limits, and allocation caps for this request. |
| 4 | Contextualize | Kernel / Request Context | Builds the per-request context: parsed request, resolved config, status slot. |
| 5 | Allocate | Kernel / Memory Arena | Creates the request's arena within the configured limits. |
| 6 | Route | Router | Maps the envelope's module and operation to exactly one Action. |
| 7 | Orchestrate | Action | Runs the computation pipeline in phases (section 5.3). Calls Repository and Computing Engine. |
| 8 | Serialize | Response | Converts the Action's result into the versioned output contract. |
| 9 | Release | Cleanup | Releases arena, database connections, buffers, and handles. |
| 10 | Emit | Main | Writes the serialized output to stdout or a file and returns the exit status. |

### 1.2 Architectural rules

- Control flows forward through the stages above. A later stage never calls
  back into an earlier one, except that Action calls Repository and Computing
  Engine and receives their results.
- Action is the only layer that sequences Repository and Computing Engine.
  Repository and Computing Engine never call each other and never call Action.
- Main drives the lifecycle but contains no computation logic. Router dispatches
  but contains no orchestration. Response serializes but contains no
  calculation.
- All database access completes in the Action's load phase, before the
  execution loop begins (section 3).
- Cleanup runs on every path, including early returns and error statuses. It is
  bound to scope (RAII) rather than to a code path that can be skipped.
- Every request owns its Request Context and Memory Arena. Do not share them
  across requests or threads, and do not store them in globals.

## 2. Modules

### 2.1 Module catalog

| Module | Role | Owns | Must not |
|---|---|---|---|
| **Main** | Request Manager | Process lifecycle, reading input, driving stages 1 to 10, mapping the final status to an exit code and output. | Parse domain fields, query the database, calculate, or contain computation rules. |
| **Kernel / Input Parser** | Input boundary | Converting raw input into the typed, versioned request envelope; syntax and shape errors. | Apply value or range validation, load data, or route. |
| **Kernel / Memory Config** | Resource limits | Arena size, batch limits, allocation caps, and defaults. | Allocate memory itself or read request payload data. |
| **Kernel / Request Context** | Per-request state | The parsed request, resolved config, arena reference, and error/status slot. | Hold hidden mutable global state or outlive the request. |
| **Kernel / Memory Arena** | Request-scoped memory | Bump-style allocation for one request and a single bulk release. | Be shared across requests or hand out ownership-transferring pointers. |
| **Router** | Route Dispatcher | Each module's route file, which maps its operations to Actions, and a small dispatcher in `kernel/` that looks the route up by module and operation. | Validate input values, orchestrate, or implement operations. |
| **Action** | Computation Orchestrator | One operation's pipeline: validate, load, transform, execute, output (section 5.3). | Contain calculation, loops over domain data, SQL, or formatting inline. |
| **Repository** | Data Access & Persistence | Bulk reads and writes through the configured database client. | Query per candle, order, or fill; depend on Laravel, PHP objects, or HTTP; run after the execution loop starts. |
| **Computing Engine** | Numerical / Processing | Domain rules and calculations in `process/`, `domain/`, and `shared/numerical/`. | Perform I/O or database access, or read global state. |
| **Response** | Serialization | Converting results into the versioned JSON CLI contract or ABI output structs. | Calculate, round, or alter computed results. |
| **Cleanup** | Resource Release | Releasing the arena, connections, buffers, and handles; safe to run more than once. | Change the response, throw, or fail the request. |

### 2.2 Dependency direction

A module may depend only on the modules listed for it. Anything not listed is
forbidden.

| Module | May depend on |
|---|---|
| Main | Kernel, Router, Cleanup |
| Kernel | `shared/` primitives only |
| Router | Action (by registration), Kernel types |
| Action | Repository, Computing Engine, Response (all from its own module), Kernel types (context, arena), `shared/` |
| Repository | Domain types, database client, `shared/` |
| Computing Engine | Domain types, `shared/numerical/` |
| Response | Domain result types, `shared/` |
| Cleanup | Kernel types |

### 2.3 Mapping to the native tree

Paths are relative to `native/`.

| Architecture module | Location |
|---|---|
| Main | `kernel/main.cpp` |
| Kernel (Input Parser, Memory Config, Request Context, Memory Arena) | `kernel/` |
| Router | `modules/<module>/` route file per module; the dispatcher that collects them lives in `kernel/` |
| Action | `modules/<module>/action/` |
| Repository | `modules/<module>/repo/` (files named `*Repository`) |
| Computing Engine | `modules/<module>/domain/`, `modules/<module>/process/`, `shared/numerical/` |
| Response | `modules/<module>/response/`; C ABI output structs are declared in `platform/ffi/` |
| Cleanup | RAII guards in `kernel/` for request-level resources, and in the owning module for module-level resources |

## 3. Responsibilities and boundaries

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
- Organize native code module-first, with layers inside each module:

  ```text
  native/
  ├── CMakeLists.txt
  ├── cmake/
  ├── kernel/
  │   ├── main.cpp                      # Main (Request Manager)
  │   └── ...                           # Input Parser, Memory Config, Request Context,
  │                                     # Memory Arena, route dispatcher, cleanup guards
  ├── platform/ffi/{include,src,tests}/
  ├── shared/numerical/
  ├── third-party/
  └── modules/
      └── <module>/                     # for example backtest, evaluation
          ├── <Module>Route.cpp/.hpp    # route file: operation -> Action
          ├── action/
          ├── repo/
          ├── domain/
          ├── process/
          ├── response/
          └── tests/
  ```

- `modules/<module>/` owns that module's route, actions, data access, domain
  rules, processes, responses, and focused tests. Add a folder only when it
  represents a real responsibility.
- `kernel/` owns `main.cpp`, request parsing, memory config, the request
  context, the memory arena, and the route dispatcher. It contains no module
  algorithms. Each module declares its own routes in its route file, and
  operation orchestration stays in the owning module's Action.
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

## 4. Style and structure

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
  constraints, wire-format rules, and numerical behavior. The structural phase
  comments required by section 5 are the one intentional exception.

## 5. File and function organization

### 5.1 One file, one goal

- Each source file (a `.cpp`/`.hpp` pair) serves exactly one goal, and the file
  name states that goal (for example `RunDatabaseBacktestAction`,
  `BacktestResultSerializer`, `BacktestDataRepository`).
- If the goal cannot be described in one sentence without "and", split the
  file. Do not let a file collect unrelated helpers; a helper needed by more
  than one file moves to its own file in the owning module's `process/` layer
  (or `shared/numerical/` when it is a small stable primitive) instead of being
  copied.

### 5.2 Simple goal: one function

- When the goal is simple, the file contains a single function. A goal is
  simple when it is one calculation or transformation, has no distinct
  phases, and can be read and verified in one pass.
- Do not split a simple function into helpers just to create structure.

### 5.3 Non-simple goal: one orchestrator plus supporting functions

- When the goal has several distinct steps (validation, loading,
  transformation, execution, output), split it into:
  - **one main (orchestrator) function**, the file's only public entry point;
  - **supporting functions**, each doing exactly one step, defined in an
    anonymous namespace in the same file.
- Supporting functions:
  - are named with a verb that states the step (`validate_input`,
    `load_snapshot`, `enrich_config`, `persist_result`);
  - take explicit inputs and outputs and return `std::expected` or a typed
    status, following sections 9 and 10;
  - are grouped under `// === Group name ===` banners, in the order the
    orchestrator calls them;
  - when their logic needs direct unit tests, move to their own file under
    `process/` (one goal each) rather than being exposed from the anonymous
    namespace.
- The orchestrator:
  - reads as a table of contents: it only calls supporting functions,
    propagates errors with early return, and wires data from one phase into
    the next;
  - contains no calculation, no loops over domain data, and no formatting or
    conversion logic inline; those belong in supporting functions;
  - is divided into phases in execution order, each marked with a one-line
    comment `// ── Phase N: NAME ──`. Use short uppercase verb names such as
    `VALIDATE`, `LOAD`, `TRANSFORM`, `EXECUTE`, `OUTPUT`; adapt the number and
    names of phases to the goal, but keep one comment per phase and no more;
  - stays short enough to read on one screen. If it grows beyond that, merge
    related steps into a supporting function or split the file by goal
    (section 5.1).
- Phase comments describe the phase's purpose only; they do not narrate
  individual statements.

Example, modeled on `RunDatabaseBacktestAction.cpp`:

```cpp
namespace nikaido::backtest {
namespace {

// === Validation ===
std::int32_t validate_request_shapes(const NkbApiRequest &request,
                                     const NkbApiResponse &response);
std::int32_t validate_input(const NkbApiDatabaseBacktestRunInput &input);

// === Database access ===
std::expected<repository::MarketDataSnapshot, std::int32_t> load_snapshot(
    Database &database, const NkbApiDatabaseBacktestRunInput &input);

// === Config enrichment ===
NkbBacktestRuntimeConfig enrich_config(
    const NkbBacktestRuntimeConfig &base,
    const repository::MarketDataSnapshot &snapshot);

// ... remaining supporting functions, one step each

} // namespace

std::int32_t run_database_action(const NkbApiRequest &request,
                                 NkbApiResponse &response) {
  // ── Phase 1: VALIDATE ──
  if (auto status = validate_request_shapes(request, response);
      status != NKB_STATUS_OK) {
    return status;
  }
  const auto &input =
      *static_cast<const NkbApiDatabaseBacktestRunInput *>(request.input);
  if (auto status = validate_input(input); status != NKB_STATUS_OK) {
    return status;
  }

  // ── Phase 2: LOAD ──
  Database database;
  repository::connect(database, make_connection(input));
  auto snapshot_result = load_snapshot(database, input);
  if (!snapshot_result) {
    return snapshot_result.error();
  }
  auto snapshot = std::move(*snapshot_result);

  // ── Phase 3: TRANSFORM ──
  auto config = enrich_config(input.config, snapshot);

  // ── Phase 4: EXECUTE ──
  RuntimeBuffers buffers;
  NkbBacktestRuntimeResult result{};
  if (auto status = run_with_buffers(snapshot, config, buffers, result);
      status != NKB_STATUS_OK) {
    return status;
  }

  // ── Phase 5: OUTPUT ──
  return input.pair_run_id != 0
             ? dispatch_persisted_result(database, output, input, snapshot,
                                         config, result, buffers)
             : dispatch_inline_result(output, snapshot, buffers, result);
}

} // namespace nikaido::backtest
```

### 5.4 File naming and placement by role

The file name states the goal (section 5.1) and its suffix states the
architectural role (section 2). The role decides the folder.

| Role | Name pattern | Folder | Public entry point | Example |
|---|---|---|---|---|
| Main | `main.cpp` | `kernel/` | `main` | `main.cpp` |
| Input parser | `<Subject>InputParser` | `kernel/` | `parse_<subject>_input` | `RequestInputParser` |
| Memory config | `MemoryConfig` | `kernel/` | `resolve_memory_config` | `MemoryConfig` |
| Request context | `RequestContext` | `kernel/` | type plus `make_request_context` | `RequestContext` |
| Memory arena | `MemoryArena` | `kernel/` | type plus allocate/release functions | `MemoryArena` |
| Route dispatcher | `ModuleRouter` | `kernel/` | `route_request` | `ModuleRouter` |
| Route file | `<Module>Route` | `modules/<module>/` | one function mapping an operation to its Action | `BacktestRoute` |
| Action | `<Verb><Noun>Action` | `modules/<module>/action/` | one `run_*` function | `RunDatabaseBacktestAction` |
| Repository | `<Noun>Repository` | `modules/<module>/repo/` | `load_*`, `persist_*` | `BacktestDataRepository` |
| Process | `<Verb><Noun>` | `modules/<module>/process/` | one `compute_*`, `apply_*`, or `build_*` function | `ComputeFillPrice` |
| Domain | `<Noun>` | `modules/<module>/domain/` | types and small value operations | `Order` |
| Response | `<Noun>Serializer` | `modules/<module>/response/` | `serialize_*` | `BacktestResultSerializer` |
| Cleanup | `<Resource>Guard` | `kernel/` or the owning module | RAII type | `DatabaseConnectionGuard` |
| Tests | `<FileUnderTest>Test` | `tests/` next to the owner | test cases | `ComputeFillPriceTest` |

- A `.hpp` declares only the file's public entry point and the types it needs.
  Everything else stays in the `.cpp` anonymous namespace (section 5.3).
- File names use `PascalCase`; the `.cpp`/`.hpp` pair shares one name.
- A file's folder and suffix must agree. A `*Repository` file outside `repo/`,
  or a calculation inside an `*Action`, is a defect.

## 6. Exact-inspired C++ types and query libraries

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

## 7. Domain types and numerical rules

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

## 8. C ABI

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

## 9. Algorithms and state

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

## 10. Errors and validation

- Validate public ABI inputs before computation, including enum ranges,
  lengths, capacities, required pointers, and finite/range constraints.
- Return a distinct status for invalid arguments, invalid values, overflow,
  insufficient output capacity, and internal failures where the ABI supports
  it.
- Use `std::expected<T, E>` for internal operations that can fail normally.
- Do not use broad catch-and-ignore handlers, silent defaults, or empty
  success results after errors.

## 11. Build and tests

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

## 12. Semantic rules

These rules fix what each term and layer means. When code disagrees with a
rule, the code is wrong unless this document is updated first.

### 12.1 Layer semantics

- **SR-1 Main manages, it does not decide.** Main only receives, drives the
  lifecycle, and emits. It contains no domain knowledge.
- **SR-2 Parsing is not validating.** The Input Parser checks syntax and shape.
  Value and range validation belongs to the Action's validate phase.
- **SR-3 Routing is a lookup.** The Router maps module and operation to an
  Action through each module's route file. An unknown route returns a typed error, never a default Action.
- **SR-4 One request, one Action.** A request is served by exactly one Action.
  Actions do not call other Actions; shared steps become Process files.
- **SR-5 Action orchestrates, it does not compute.** An Action follows section
  5.3: it calls supporting functions, propagates errors, and wires phase
  outputs. It contains no calculation or formatting.
- **SR-6 Repository moves data, it does not interpret it.** A Repository reads
  and writes in bulk and returns plain data. Computation rules do not live there.
- **SR-7 Computing Engine is pure and I/O-free.** Given the same input it
  returns the same output. It does no I/O, database access, or clock/randomness
  access except through explicit parameters (a seed, section 9).
- **SR-8 Response serializes, it does not calculate.** It formats values it is
  given, applying scale conversion only at the boundary (section 7).
- **SR-9 Cleanup is total and silent.** It runs on every path, is idempotent,
  and cannot change the status already decided for the response.

### 12.2 Dependency and data-flow semantics

- **SR-10 Dependencies point inward.** They follow the table in section 2.2.
  Computing Engine and Domain depend on no I/O module.
- **SR-11 Repository and Computing Engine are siblings.** They meet only
  inside an Action, through plain data structures.
- **SR-12 Load finishes before execute begins.** No database or file access in
  the execution loop (section 3).
- **SR-13 Data flows explicitly.** Each phase's output is a named value passed
  to the next phase. No hidden channel through globals, singletons, or
  mutable members.
- **SR-14 Boundary structs stay at the boundary.** ABI wire structs may enter
  Process inputs (section 3) but do not leak into Domain types without a
  concrete need.

### 12.3 Memory and lifetime semantics

- **SR-15 The arena belongs to the request.** Memory allocated from it is
  valid until Cleanup and never returned across the ABI as an owned pointer.
- **SR-16 Limits come from Memory Config.** Allocation and batch sizes are
  checked against the resolved limits; exceeding them returns a typed error.
- **SR-17 Ownership is visible.** A function either borrows (`const &`,
  `std::span`) or receives ownership by value or by `std::unique_ptr`.
  Raw owning pointers are forbidden.
- **SR-18 Every acquired resource has a guard.** Connections, buffers, and
  handles are released by RAII types, not by manual calls on the success path.

### 12.4 Status and error semantics

- **SR-19 Every failure has a typed status.** Use `std::expected` internally
  and status codes at the ABI (sections 8 and 10). Success-shaped values after
  an error are forbidden.
- **SR-20 Errors propagate by early return.** The orchestrator returns the
  first failing status unless the step is defined to accumulate errors
  (`Validated`, section 6).
- **SR-21 Errors are translated once, at the boundary.** Exceptions are caught
  at the exported boundary and mapped to a status. Response serializes that
  status; it does not invent new meanings.

### 12.5 Naming semantics

- **SR-22 A name states the role and the goal.** Role suffixes follow section
  5.4. Functions start with a verb that matches their layer: `validate_*`,
  `load_*`, `compute_*`, `serialize_*`, `release_*`.
- **SR-23 Terms are reserved.** *Action*, *Repository*, *Router*, *Response*,
  and *Process* name architectural roles only. Do not use them for unrelated
  helpers or types.
- **SR-24 Phase names are fixed vocabulary.** Use `VALIDATE`, `LOAD`,
  `TRANSFORM`, `EXECUTE`, `OUTPUT` (section 5.3). Add a new phase name only when
  none of these describes the step.

### 12.6 Review checklist

Before merging native code, confirm:

1. The file has one goal and its name and folder match its role (sections 5.1
   and 5.4).
2. Dependencies follow section 2.2 and no layer reaches around the Action.
3. The Action reads as a table of contents with ordered phases (section 5.3).
4. No database access happens after the execution loop starts.
5. Every resource has a guard and every failure has a typed status.
6. Tests cover domain edge cases, ABI validation, and the affected contract
   (section 11).
7. This document and the module README are updated if the architecture, ABI,
   directory layout, or build workflow changed.