#![allow(clippy::expect_used)]

use nikaido_strategy::strategy::{PreviousCandle, StrategyState, evaluate_strategy};
use numerical::fixed_point::SCALE;

fn advance_to_close(state: &mut StrategyState, index: usize, close: i64) {
    let timestamp = format!("2026-01-01 {:02}:{:02}:00", index / 60, index % 60);
    for phase in 0..=6 {
        let decision = evaluate_strategy(
            state,
            phase,
            &timestamp,
            close,
            close,
            close,
            PreviousCandle {
                low: Some(close),
                high: Some(close),
                bid_low: Some(close),
                ask_high: Some(close),
            },
            &[],
            1_000 * SCALE,
            SCALE,
        )
        .expect("valid strategy event");
        if phase != 0 {
            assert_eq!(decision.signal, 0);
        }
    }
}

fn state_with_pending_long_signal() -> StrategyState {
    let mut state = StrategyState::default();
    for index in 0..199 {
        advance_to_close(&mut state, index, 100 * SCALE);
    }
    advance_to_close(&mut state, 199, 130 * SCALE);
    state
}

#[test]
fn generates_a_long_signal_after_an_ema_cross_and_enters_next_open() {
    let mut state = state_with_pending_long_signal();
    let entry = evaluate_strategy(
        &mut state,
        0,
        "2026-01-01 04:00:00",
        130 * SCALE,
        130 * SCALE,
        130 * SCALE,
        PreviousCandle {
            low: Some(100 * SCALE),
            high: Some(130 * SCALE),
            bid_low: None,
            ask_high: None,
        },
        &[],
        1_000 * SCALE,
        SCALE,
    )
    .expect("entry decision is valid");

    assert_eq!(entry.signal, 1);
    assert_eq!(entry.stop_loss, Some(100 * SCALE));
    assert_eq!(entry.take_profit, Some(190 * SCALE));
    assert!(entry.quantity.is_some_and(|quantity| quantity > 0));
}

#[test]
fn does_not_enter_when_the_previous_candle_has_no_stop_price() {
    let mut state = state_with_pending_long_signal();

    let decision = evaluate_strategy(
        &mut state,
        0,
        "2026-01-01 04:00:00",
        130 * SCALE,
        130 * SCALE,
        130 * SCALE,
        PreviousCandle::default(),
        &[],
        1_000 * SCALE,
        SCALE,
    )
    .expect("missing prior prices suppress an entry");

    assert_eq!(decision.signal, 0);
}
