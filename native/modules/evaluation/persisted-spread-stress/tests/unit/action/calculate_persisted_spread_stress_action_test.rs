#![allow(clippy::expect_used)]

use persisted_spread_stress::action::calculate_persisted_spread_stress_action::{
    ActionError, calculate_persisted_spread_stress_action,
};
use persisted_spread_stress::kernel::config_input_parser::PersistedSpreadStressInput;

fn input(output_capacity_limit: usize) -> PersistedSpreadStressInput {
    PersistedSpreadStressInput {
        result_json: r#"{"result":{"pair":"EUR/USD","results":[],"order_history":[]}}"#.to_owned(),
        addition_pips: 1.0,
        synthetic: true,
        output_capacity_limit,
    }
}

#[test]
fn requires_capacity_for_result_bytes_and_terminator() {
    let initial_result = calculate_persisted_spread_stress_action(&input(4096))
        .expect("synthetic spread stress should calculate");
    let result_size = serde_json::to_vec(&initial_result)
        .expect("spread stress result should serialize")
        .len();

    assert_eq!(
        calculate_persisted_spread_stress_action(&input(result_size)),
        Err(ActionError {
            code: "output_overflow",
            message: "The persisted spread stress result exceeds the configured output capacity.",
            exit_code: 2,
        })
    );
    assert!(calculate_persisted_spread_stress_action(&input(result_size + 1)).is_ok());
}
