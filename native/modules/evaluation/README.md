# Evaluation module

Evaluation calculations that are independent of persistence and HTTP belong
here, organized into their own `Data`, `Domain`, and `Process` layers when
those responsibilities become necessary.

The Monte Carlo calculation is implemented in
[`Process/MonteCarlo.cpp`](./Process/MonteCarlo.cpp). Its C ABI wrapper remains
in `platform/ffi/`; this module owns input validation, seeded sampling, equity
projection, and drawdown calculation.
