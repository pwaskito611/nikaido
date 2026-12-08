# Rust Coding Standards

These standards apply to the native Rust projects. Native is a collection of independent projects: one dumb control plane and one project per micro-service, each service owning exactly one action. Projects communicate only through the CLI. Each project targets the Rust 2024 edition on the stable toolchain pinned in its own `rust-toolchain.toml`, with clippy and rustc warnings denied. Prefer explicit free functions, data-oriented transformations, and visible state over trait hierarchies or hidden mutation.

## 1. Architecture

Native code is a collection of independent projects, not one big codebase: a control plane project and one project per micro-service. Each service is its own binary and owns exactly one action. Projects talk to each other only through the CLI. A request enters through the control plane, which forwards it unchanged to the right service. The service runs one lifecycle, owns its context and memory, and produces one response. Only immutable process-level configuration may outlive a request.

```text
CLI
  -> Control plane project      (dumb: picks the service, forwards, nothing else)
       == CLI contract: args, stdin, stdout, stderr, exit status ==
  -> Service project
       main + kernel/           (lifecycle, parser, config, context, arena, cleanup)
         -> action              (the service's one action)
              -> process        (service procedures)
                   -> repo      (bulk data access)
              -> repo           (bulk data access)
       domain/                  (enums, available to every layer of the service)
  -> stdout / file
```

### 1.1 Layer responsibilities

| Layer | Owns | Must not |
|---|---|---|
| Control plane | Select the service named on the CLI, forward arguments and stdin unchanged, relay stdout, stderr, and exit status | Parse payloads, validate, compute, load data, hold state, or contain any domain knowledge |
| Main | Service process lifecycle, input/output, exit status | Parse domain fields, query data, calculate, or contain domain rules |
| Kernel | Input parser (syntax and shape into a typed, versioned request envelope), memory config, request context, request arena, cleanup guards | Validate domain values/ranges, hold global mutable state, be shared across requests/threads, or contain service algorithms |
| Action | The service's single operation: validate, load, invoke processes, produce the response | Implement domain algorithms, run SQL, contain long execution loops, or call another Action |
| Process | Service-specific domain procedures and execution: slippage calculation, partial-fill handling, backtest runtime, serialization | Own the request lifecycle, run SQL or file I/O itself (data access goes through Repository), or hide unrelated responsibilities |
| Repository | Bulk reads/writes using the configured database client | Query per candle/order/fill, interpret data, depend on Laravel/PHP/HTTP, or be called inside the execution loop |
| Domain | Enums only: closed sets shared across the service's layers (sides, order kinds, statuses, error kinds) | Hold types with behavior, perform I/O, orchestrate, or contain procedures |
| Shared numerical primitives | Small reusable low-level calculations used by multiple processes | Own service workflows, perform I/O, or become a dumping ground for domain-specific logic |

### 1.2 Dependency direction

A dependency not listed below is forbidden. Inside a project, use paths enforce it. Between projects there are no Cargo dependencies except pinned library projects (section 2.2); the control plane and the services depend on each other only through the CLI contract, never through Cargo.

| Module | May depend on |
|---|---|
| Control plane | No other native project; it only starts service binaries by name |
| Main | Kernel, the service's Action |
| Kernel | Pinned library projects only (e.g. `numerical`) |
| Domain | Nothing beyond `core`/`std`; enums only |
| Action | Same-service Domain, Process, and Repository; Kernel context/arena; pinned library projects |
| Process | Same-service Domain, Repository, other narrowly scoped same-service processes, and the `numerical` library project |
| Repository | Same-service Domain, database client, pinned library projects |

Action is the only layer Main calls, and it calls Process and Repository directly. Process may call Repository (`process -> repo`) for bulk reads and writes; Repository never calls Process or Action, and nothing calls Action except Main. A Process may compose other focused processes when that composition is part of its procedure. Service-specific serializers are Processes; the outer CLI response envelope remains the responsibility of Main. Shared numerical primitives are lower-level building blocks, not a home for service workflows. Control otherwise flows forward; no layer reaches around its owner. All bulk data access finishes before the execution loop begins.

Cleanup runs on every path, including early returns and unwinding, and is scope-bound through `Drop` guards owned by the kernel. Request Context and Memory Arena are never shared across requests or threads and are never stored in globals (`static`, `OnceLock`, `thread_local!`, `lazy_static`).

### 1.3 Control plane and services

- The control plane is its own project, a binary crate named `control-plane`. Its whole job: read the service name from the CLI, start that service's binary, pass the remaining arguments and stdin through unchanged, and relay stdout, stderr, and the exit status.
- The control plane does no computation, parsing, validation, or defaulting, and has no knowledge of any request payload.
- An unknown service name returns a typed error and a non-zero exit status; there is no default service.
- A service is its own project with exactly one action. A second operation is a second project, never a second action in the same one.
- The control plane and the services are coupled only by the CLI contract: command-line arguments, stdin, stdout, stderr, and exit status. Request and response are versioned envelopes, and a service rejects an unsupported version with a typed error. No linking, no shared memory, and no Cargo dependency between them.
- Services do not call each other and share no state. Code is shared only through small versioned library projects pulled in as pinned dependencies.
- Sequencing several services (ordering, retries, combining results) belongs to Laravel, never to the control plane.

## 2. Runtime boundaries and project structure

### 2.1 Laravel, standalone engine, and strategy code

Laravel owns HTTP handling, request validation, queues, and application orchestration, including any sequencing across services. It passes resolved database connection settings and backtest configuration to the service through the CLI contract when a service must load persisted market data.

Rust service Repository code uses the configured database client and bulk queries. It must not depend on Laravel, PHP objects, or HTTP services. A service may load market/auxiliary data during one-shot initialization when that is more efficient than transferring it through PHP; bulk access finishes before the execution loop.

Each service owns its process lifecycle, reads the input the control plane hands over through the CLI, and writes stdout/file output. PHP may orchestrate the application but must not own execution-sized market-data snapshots or simulation state.

The built-in strategy algorithm and its Rust types live in the `nikaido-strategy` library under root `src/`. The backtest service depends on that library and calls it from its ordered intrabar event loop through the thin `process::strategy` re-export. Keep one authoritative algorithm; do not duplicate it in the service or retain a parallel PHP strategy implementation.

### 2.2 Project layout

Each CLI project is its own top-level folder with no root Cargo workspace. Paths inside a project are relative to that project's root. The strategy library is the deliberate exception: it is a Rust crate under repository root `src/`, consumed by the backtest service as a local path dependency so the event loop calls the single source of built-in strategy behavior.

```text
control-plane/                 # project: dumb forwarder, CLI -> service binary
├── Cargo.toml
├── Cargo.lock
├── rust-toolchain.toml
└── src/main.rs

<service>/                     # project: one binary, one action (e.g. run-backtest)
├── Cargo.toml
├── Cargo.lock
├── rust-toolchain.toml
├── rustfmt.toml
├── README.md
├── src/
│   ├── main.rs                # lifecycle, input/output, exit status
│   ├── kernel/                # parser, config, context, arena, cleanup
│   ├── action/                # the service's one action
│   ├── process/               # service procedures
│   ├── repo/                  # bulk data access
│   └── domain/                # enums only
└── tests/                     # integration, contract, parity

numerical/                     # library project: small, stable numerical primitives

<repository>/src/              # nikaido-strategy library called by backtest
├── Cargo.toml
├── Cargo.lock
├── rust-toolchain.toml
├── README.md
├── src/
│   ├── lib.rs
│   └── strategy.rs
└── tests/
```

Each service project contains `main.rs` plus five architectural parts: `kernel/`, `action/`, `process/`, `repo/`, and `domain/`. `kernel/` holds the parser, memory config, request context, arena, and cleanup guards, and contains no service algorithms; `action/` holds the service's single action; `process/` executes service-specific procedures and serialization; `repo/` handles bulk data access; `domain/` holds enums only. Do not add `route/`, `response/`, or `utils/` layers. Keep tests in the project's `tests/` directory; `#[cfg(test)]` submodules inside layer files are not used. Every project has its own `Cargo.toml`, `Cargo.lock`, `rust-toolchain.toml`, lint configuration, and README, and is built, tested, and released independently. There is no root workspace. The backtest service's local path dependency on `nikaido-strategy` is intentional; `control-plane` contains no service code and depends on no native project. The `numerical` library remains limited to small, stable primitives shared by the Rust crates that need them. `target/` and build artifacts stay out of source control.

## 3. Style and code structure

- Prefer free functions in descriptive modules such as `nikaido::strategy`, `nikaido::backtest`, or `nikaido::execution`.
- Prefer plain structs and enums, fixed-width integers, slices (`&[T]`, `&mut [T]`), and explicit input/output parameters. Keep state explicit and transformations between input, intermediate, and output data visible.
- Avoid unnecessary trait hierarchies, `dyn Trait` objects, hidden mutation, global mutable state, `static mut`, interior mutability (`RefCell`, `Mutex`) without a stated need, and macros without a stated need. A trait is allowed only when more than one real implementation exists.
- Keep each function focused on one calculation or transformation. Service-specific algorithms belong in `process/`; reusable low-level numerical primitives may live in `numerical`. Make ordering, rounding, and state updates apparent.
- Prefer named intermediate values and traceable steps over dense expressions or long iterator chains whose evaluation order or allocations are hard to inspect.
- Bindings are immutable by default; add `mut` only where state changes. Use `Copy` value semantics for small domain values, and `Box`/`Rc`/`Arc` only when dynamic ownership is required. Prefer borrowing (`&T`) over cloning; every `.clone()` on a non-trivial value needs a reason.
- Naming: `snake_case` for functions, variables, modules, and files; `PascalCase` for types and traits; `SCREAMING_SNAKE_CASE` for constants. Import the items a file directly uses; do not use glob imports (`use foo::*`) outside of tests.
- Formatting is owned by rustfmt with the project's `rustfmt.toml`; do not hand-format against it.
- `unsafe` is denied by default. The active backtest service has no Strategy
  ABI adapter; every Rust module must remain safe.

### 3.1 Algorithm comments

- Every distinct algorithmic step inside a function must be introduced by a comment stating what the step does in domain terms. Add why when correctness depends on a constraint, invariant, or domain rule.
- Good: `// Consume entry lots in FIFO order.` Bad: `// Increment i.`
- A comment must add information, not restate the next line. If the operation is unclear, extract a named intermediate value.
- Put the comment before the step. Do not place comments inside multiline expressions or iterator chains; extract and name the intermediate instead.
- Keep domain constraints, wire-format rules, and numerical behavior next to the code that enforces them.
- Phase comments in an orchestrator and step comments inside functions serve different purposes; use both where applicable.

## 4. File and function organization

### 4.1 One file, one goal

Each `.rs` file serves exactly one goal, stated by its name (e.g. `run_database_backtest_action.rs`, `backtest_result_serializer.rs`, `backtest_data_repository.rs`). If the goal cannot be described in one sentence without "and", split it. Shared helpers move to their own file in the owning service's `process/` layer, or to `numerical` when they are small, stable primitives; do not copy them.

A file exposes only its public entry point (and the types that entry point needs) with `pub`. Every support function is private: no `pub`, no `pub(crate)`, no `pub(super)`. If another file needs a support function, it has become its own goal: move it to its own `process/` file with its own public entry point. File names use `snake_case`, and the type or function a file owns is named to match; folder and suffix must match the role. A Process file represents one independently meaningful service-specific procedure; examples include `calculate_slippage.rs`, `apply_partial_fill.rs`, and `run_backtest_runtime.rs`.

### 4.2 Simple and multi-step goals

A simple goal (one calculation/transformation, no distinct phases, verifiable in one pass) uses one function. Do not split it into helpers merely for structure.

A multi-step goal uses one public orchestrator plus supporting private functions in the same file:

- Supporting functions are private, each performs one step, use verb-first names (`validate_input`, `load_snapshot`, `enrich_config`, `persist_result`), take explicit inputs/outputs, and return `Result` or a typed status.
- Group helpers with `// === Group name ===` banners in the order called by the orchestrator.
- Move a helper to its own `process/` file only when it needs direct unit testing or has become an independent goal; it then gets its own public entry point.
- The orchestrator reads like a table of contents: it calls helpers, wires named phase outputs, and propagates errors with `?`. It contains no domain calculation, domain-data loops, formatting, or conversion inline.
- Mark each phase once, in execution order, with `// ── Phase N: NAME ──`. Use VALIDATE, LOAD, TRANSFORM, EXECUTE, and OUTPUT where applicable; add another name only when none fits.
- Keep the orchestrator to roughly one screen. If it grows beyond that, consolidate related steps into a supporting function or split the file by goal.
- Phase comments describe stage purpose; step comments describe algorithmic actions inside helper bodies.

```rust
pub fn run_database_backtest(
    ctx: &mut RequestContext<'_>,
) -> Result<BacktestOutcome, ActionError> {
    // ── Phase 1: VALIDATE ──
    let config = validate_input(ctx.request())?;

    // ── Phase 2: LOAD ──
    let snapshot = load_snapshot(ctx, &config)?;

    // ── Phase 3: TRANSFORM ──
    let prepared = prepare_inputs(ctx.arena(), &config, &snapshot)?;

    // ── Phase 4: EXECUTE ──
    let result = execute_runtime(&prepared)?;

    // ── Phase 5: OUTPUT ──
    serialize_result(&result)
}
```

### 4.3 File naming and placement

| Role | Name pattern | Folder (project-relative) | Public entry point |
|---|---|---|---|
| Control plane | `main.rs` | `control-plane/src/` | `main` |
| Service main | `main.rs` | `src/` | `main` |
| Input parser | `<subject>_input_parser.rs` | `src/kernel/` | `parse_<subject>_input` |
| Memory config | `memory_config.rs` | `src/kernel/` | `resolve_memory_config` |
| Request context | `request_context.rs` | `src/kernel/` | type + `make_request_context` |
| Memory arena | `memory_arena.rs` | `src/kernel/` | type + allocate/release functions |
| Action | `<verb>_<noun>_action.rs` | `src/action/` | `run_*` |
| Process | `<verb>_<noun>.rs` | `src/process/` | `compute_*`, `apply_*`, `build_*` |
| Repository | `<noun>_repository.rs` | `src/repo/` | `load_*`, `persist_*` |
| Domain | `<noun>.rs` | `src/domain/` | `pub enum <Noun>` |
| Cleanup | `<resource>_guard.rs` | `src/kernel/` or the owning layer | `Drop` type |
| Tests | `<file_under_test>_test.rs` | `tests/` | test cases |

## 5. Rust types and query composition

`pandu/exact` is a PHP library; do not add its runtime or duplicate its APIs as a native dependency. Use standard Rust facilities where they clarify domain intent. This is an Exact-inspired developer-experience guideline, not a requirement to wrap standard types or use every facility in every module.

| Concept | Preferred Rust facility | Guidance |
|---|---|---|
| Option<T> | `Option<T>` | Use `None`; combinators `map`, `and_then`, `ok_or`, `unwrap_or_else` when clearer, otherwise `match` / `if let` |
| Either / Result | `Result<T, E>` | Value-or-error with `?`; use a two-variant enum for symmetric alternatives |
| Validated | `Result<T, Vec<E>>` + helpers | Accumulate independent errors explicitly |
| Tuple / Pair | tuples and destructuring | Prefer named structs for domain meaning or cross-function values |
| Variant / matcher | `enum`, `match` | Exhaustive matching on closed alternatives; no `_ =>` wildcard on domain enums, so new variants force a compile error |
| Vec<T> / Deque<T> | `Vec<T>` / `VecDeque<T>` | Use standard mutable containers for owned input/output buffers |
| Range / LazySeq | Iterator adapters, `std::iter` | Lazy by default; `collect` only where materialization is intended |
| LINQ-style query | `std::iter` adapters | Use for clear query composition; do not add `itertools` or build a second bespoke query layer without a concrete need |

Type preferences:

- Prefer `Vec<T>` over arrays for data whose size is only known at runtime, and pass it on as a slice (`&[T]` / `&mut [T]`). Use an array `[T; N]` only when the fixed size is part of the domain contract.
- Prefer enums over strings for closed sets of values (side, order kind, status, service name). Parse the string once at the input boundary into an enum with `FromStr` or `TryFrom`; an unknown value becomes a typed error. Do not match on `&str` to decide behavior below the parser.
- Prefer structs with named fields over tuples, `HashMap<String, _>`, or other untyped maps for data that carries domain meaning. Prefer a struct over a long parameter list.

Implementation rules:

- Prefer standard value types on cold paths such as config validation, repository result handling, and boundary conversion. Keep mappings explicit with `From`/`TryFrom` between boundary types and domain types; do not create a general compatibility layer.
- In hot paths (candle/event iteration), prefer straightforward `for` loops over contiguous slices. Use iterator chains only when they clarify intent without obscuring state changes or adding material allocations. Avoid `Box<dyn Iterator>` in hot paths.
- Important ordering, mutation, error handling, and expensive computation belong in named free functions, not hidden in long iterator chains. Prefer explicit loops when state changes, early exits, validation, or ordering are central.
- Benchmark a hot-path abstraction (with `criterion` or an equivalent harness) when its cost is measurable; retain it only when representative performance is acceptable.
- Prefer stable language features. Do not use nightly-only features (`std::generator`, `portable_simd`, and similar) without an explicit toolchain decision recorded in this document.
- Do not add crates preemptively; keep dependencies tied to concrete operations and pin them in `Cargo.lock`. Every new dependency needs a one-line justification in the PR.
- Avoid materializing large input iterators unless ownership, reuse, or algorithm requirements justify it. Name/document materialization so its memory cost is visible.

## 6. Domain types and numerical rules

- Use domain-specific newtypes to prevent mixing prices, quantities, and money: `struct Price(i64)`, `struct Quantity(i64)`, `struct Money(i64)`. Do not use type aliases for this purpose, because aliases do not prevent mixing.
- Financial values use signed fixed-point `i64` with an explicit scale. Current scale: `1e8` for price, quantity, and money (`const SCALE: i64 = 100_000_000;`).
- Never pass `f32`/`f64` values through the backtest computation path. Convert to floating point only at existing presentation or persistence boundaries that require it.
- When quantization is required, use half-away-from-zero rounding (`i64::round_ties_away_from_zero` does not exist for integers; implement it explicitly in `numerical`). Do not round intermediate values unless the domain operation requires quantization.
- Use `i128` for intermediate products and quotients when scaling (e.g. `price * quantity / SCALE`), then narrow with `i64::try_from` and return a typed error on failure.
- Check overflow and invalid divisors explicitly with `checked_add`, `checked_sub`, `checked_mul`, `checked_div`, and return a typed error. Never use `wrapping_*` or `saturating_*` on money, price, or quantity unless the domain operation defines that behavior and a comment says so. Never silently wrap, saturate, or substitute a success-shaped value.
- Each project's release profile sets `overflow-checks = true` as a backstop; it does not replace explicit checked arithmetic.
- Do not use `as` for narrowing or sign-changing numeric conversions; use `try_from` / `try_into`. Lint: `clippy::cast_possible_truncation`, `clippy::cast_sign_loss`.
- Test positive and negative halfway cases, scale boundaries, representable extrema (`i64::MIN`, `i64::MAX`), invalid inputs, and overflow.

## 7. Algorithms and state

- Implement algorithms as pure functions where possible. Pass changing simulation state explicitly (`&mut State`) and make each event's state transitions visible and ordered.
- Separate loading and validation from computation; the engine receives validated, self-contained inputs.
- Preserve backtest behavior deliberately: event ordering, warmup data, execution schedule, order lifecycle, partial fills, cash flows, fees, slippage, and strategy state are all contract behavior.
- Make randomness explicit: accept a seed, define the generator and sampling mapping (a named, version-pinned generator, never `thread_rng`), and test reproducibility.
- Do not iterate `HashMap`/`HashSet` where order affects results; use `BTreeMap`, sorted `Vec`, or an explicitly seeded hasher. Do not read the clock or environment inside a Process.
- During migration, define which layer owns each algorithm and maintain parity tests. Do not leave a second implementation silently authoritative after porting only a hot calculation.

## 8. Errors and validation

- Validate public inputs before computation: enum ranges, lengths, and finite/range constraints.
- Distinguish invalid arguments, invalid values, overflow, and internal failures with typed error enums, one per layer where useful, converted at layer edges with `From`.
- Use `Result<T, E>` for internal operations that can fail normally. Use status codes at public entry points.
- Propagate failures by early return with `?`. Accumulate errors only when the operation explicitly requires it (e.g. Validated).
- Do not use `Box<dyn Error>` or `anyhow` in Action, Process, Repository, Domain, or Kernel code. The application boundary may format errors for output but does not invent error meaning.
- Do not use `unwrap`, `expect`, `panic!`, `unreachable!` on reachable paths, `todo!`, or unchecked indexing (`v[i]`) in non-test code; use `get`, pattern matching, or iterators. Enforce with `clippy::unwrap_used`, `clippy::expect_used`, `clippy::panic`, `clippy::indexing_slicing`, and `clippy::todo`. An `expect` on a provably impossible case needs an inline justification and an explicit `#[allow]` with a reason.
- Do not discard results (`let _ = fallible();`, `.ok()` to ignore) and do not use silent defaults or success-shaped results after failure.
- Convert panics once at the public application boundary (`catch_unwind` in Main). Main/application boundary serializes the decided status; it does not invent error meaning.

## 9. Build, tests, and review

- Build with the toolchain pinned in the project; the project denies warnings (`[lints]` plus `-D warnings` in CI). Resolve warnings introduced by changes.
- Required lint gate: `cargo fmt --check` and `cargo clippy --all-targets -- -D warnings`.
- Add native unit tests for domain rules and edge cases, not only happy paths.
- Add PHP/CLI contract tests for JSON CLI validation and conversion to persisted result shapes. Test each service's CLI contract (arguments, stdin, stdout, stderr, exit status, envelope version), and test that the control plane forwards input and exit status unchanged.
- Add parity fixtures against established backtest behavior before removing or bypassing the PHP implementation.
- After changes to a project, run in that project: `cargo build` and `cargo test`. Run Laravel tests when adapters, persisted shapes, or orchestration change.
- Update this document and the affected service README when the numerical rules, directory structure, or build workflow changes.

### 9.1 Merge checklist

1. Does each file have one goal, with a matching name, folder, and role?
2. Does the service own exactly one action, does the control plane only forward the CLI, and are the projects coupled only by the CLI contract?
3. Do dependencies follow section 1.2, with no layer bypassing Action?
4. Is every support function private, with only the entry point `pub`?
5. Are closed sets of values enums parsed once at the input boundary, and is data held in `Vec`/slices and named structs rather than arrays, strings, tuples, or maps?
6. Does the Action read as an ordered, phase-based table of contents?
7. Does all bulk data access finish before the execution loop begins?
8. Are ownership, borrows, and resource lifetimes explicit and guarded by `Drop`?
9. Does every failure have a typed error, with errors propagated rather than hidden, and no `unwrap`/`expect`/`panic` on reachable paths?
10. Is `unsafe` absent from every project (`#![forbid(unsafe_code)]`)?
11. Do tests cover domain edge cases and affected contracts/parity?
12. Were architecture, numerical, build, or directory changes reflected in this document and the service README?

## 10. Normative semantic rules

These rules are invariants. If code disagrees with them, the code is wrong unless this document is updated first.

1. **Domain holds enums.** `domain/` contains enums only; types with behavior and procedural work belong in `process/` or in the file that owns them.
2. **The control plane is dumb.** It forwards the CLI to the right service and relays the result; no parsing, validation, or computation. Control plane and services are separate projects coupled only by the CLI contract.
3. **One service, one action.** A service owns exactly one action; a new operation is a new service. Actions do not call other Actions, and services do not call each other.
4. **Main manages; it does not decide.** It receives input, drives lifecycle, and emits output; it contains no domain knowledge.
5. **Parsing is not validation.** The kernel parser checks syntax and shape; Actions validate values and ranges.
6. **Unknown services fail.** The control plane returns a typed error for an unknown service, never a default service.
7. **Action orchestrates; it does not compute.** It validates, loads, transforms, executes, and outputs by calling helpers and wiring phase results.
8. **Repository moves data; it does not interpret it.** It performs bulk I/O and returns plain data.
9. **Process computes; it reaches data only through Repository.** It performs no direct I/O; clock, randomness, and external data are explicit inputs. Given the same inputs and deterministic seed, it produces the same result, and its Repository calls are bulk and finish before the execution loop.
10. **Serialization has one owner.** Service-specific serialization is a Process; Main emits the outer CLI envelope.
11. **Cleanup is total and silent.** It runs on every path including unwinding, is idempotent, never panics in `Drop`, and cannot change the response/status.
12. **Dependencies point forward.** Action calls Process and Repository, Process calls Repository, and nothing calls back up. Shared numerical primitives do not depend on service workflows or I/O.
13. **Load precedes execute; data flow is explicit.** No data access in the execution loop; each phase passes named values, not hidden global channels.
14. **Ownership and errors are explicit.** Arena lifetime is request-scoped and expressed as a lifetime (`'req`); limits come from Memory Config; functions visibly borrow or own; every acquired resource has a `Drop` guard; failures use typed errors and early returns.
15. **Names state role and goal; support functions are private.** Role suffixes/folders follow section 4.3; functions use layer-appropriate verbs (`validate_*`, `load_*`, `compute_*`, `serialize_*`, `release_*`). Reserved terms Action, Repository, and Process name architectural roles only.
16. **Phase vocabulary is stable.** Use VALIDATE, LOAD, TRANSFORM, EXECUTE, and OUTPUT; add a phase name only when none describes the work.
17. **Unsafe is not used.** Every project declares `#![forbid(unsafe_code)]`.