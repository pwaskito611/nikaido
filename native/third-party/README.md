# Native C++ modules

## CppLinq

- Upstream: [Berrysoft/CppLinq](https://github.com/Berrysoft/CppLinq)
- Revision: `28a8097c332fca4d97b029c86771fe5867fe56f1`
- License: MIT; see [`cpp-linq/LICENSE`](./cpp-linq/LICENSE)
- Used by the portfolio event-ordering kernel for range-to-index projection.

Only this dependency is vendored. Add other Exact C++ analogues (such as
`immer`) only when a native kernel needs their semantics; C ABI buffers remain
ordinary contiguous C-compatible storage.

## ormpp

- Upstream: [qicosmos/ormpp](https://github.com/qicosmos/ormpp)
- Revision: `c5a63f5bb5ccae8740754d4c744815876ff7656f`
- License: Apache-2.0; the source is fetched by CMake at the pinned revision.
- The backtest repository uses ormpp with the system MariaDB/MySQL client
  library. The repository integration test also exercises the same queries
  against system SQLite.
