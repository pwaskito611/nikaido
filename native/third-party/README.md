# Native C++ modules

## CppLinq

- Upstream: [Berrysoft/CppLinq](https://github.com/Berrysoft/CppLinq)
- Revision: `28a8097c332fca4d97b029c86771fe5867fe56f1`
- License: MIT; see [`cpp-linq/LICENSE`](./cpp-linq/LICENSE)
- Used by the portfolio event-ordering kernel for range-to-index projection.

Only this dependency is vendored. Add other Exact C++ analogues (such as
`immer`) only when a native kernel needs their semantics; C ABI buffers remain
ordinary contiguous C-compatible storage.
