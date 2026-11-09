# Events runner

`EventsRunner` owns iteration over a prepared event sequence and invokes the
single-event strategy calculation in `src/main.cpp`, carrying its state
forward. It performs no data loading or order simulation.

The runner accepts one execution context per event. Capital can change after
each simulated event, so the Laravel backtest currently still advances strategy
events lazily alongside its PHP order simulator. The batch runner is not wired
into production until order/capital simulation moves to
`native/modules/backtest/`.
