# Control plane

The control plane is a dumb CLI forwarder. Invoke it with a service name,
followed by that service's unchanged arguments:

```text
control-plane backtest --key <key> --config <file>
control-plane evaluation --key <key> --config <file>
control-plane performance-metrics --key <key> --config <file>
control-plane persisted-pair-metrics --key <key> --config <file>
control-plane persisted-spread-stress --key <key> --config <file>
control-plane persisted-stress-metrics --key <key> --config <file>
control-plane persisted-overall-evaluation --key <key> --config <file>
```

The `backtest`, `evaluation`, `performance-metrics`, and
`persisted-pair-metrics`, `persisted-spread-stress`, and
`persisted-stress-metrics` service executables are resolved from
`NIKAIDO_BACKTEST_SERVICE`, `NIKAIDO_EVALUATION_SERVICE`,
`NIKAIDO_PERFORMANCE_METRICS_SERVICE`, and
`NIKAIDO_PERSISTED_PAIR_METRICS_SERVICE`,
`NIKAIDO_PERSISTED_SPREAD_STRESS_SERVICE`, and
`NIKAIDO_PERSISTED_STRESS_METRICS_SERVICE`, respectively. The persisted
overall evaluation service is resolved from
`NIKAIDO_PERSISTED_OVERALL_EVALUATION_SERVICE`. The control plane forwards
stdin, stdout, stderr, and the service's exit code without reading its request
or response payload. Unknown service names fail with a non-zero status; there
is no default service.

Build and test this independent project with `cargo build --release` and
`cargo test`.
