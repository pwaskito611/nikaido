use persisted_pair_metrics::action::calculate_persisted_pair_metrics_action::{
    ActionError, validate_request,
};
use persisted_pair_metrics::kernel::config_input_parser::{
    DatabaseConfig, PersistedPairMetricsInput,
};

fn database() -> DatabaseConfig {
    DatabaseConfig {
        host: "localhost".to_owned(),
        username: "nikaido".to_owned(),
        password: String::new(),
        database: "nikaido".to_owned(),
        port: 3306,
    }
}

#[test]
fn rejects_zero_run_identifiers_before_connecting_to_the_database() {
    let input = PersistedPairMetricsInput {
        run_id: 0,
        pair_run_id: 7,
    };

    assert_eq!(
        validate_request(&input, &database()),
        Err(ActionError {
            code: "invalid_configuration",
            message: "The persisted pair metrics request is invalid.",
            exit_code: 2,
        })
    );
}

#[test]
fn rejects_incomplete_database_configuration_before_connecting() {
    let input = PersistedPairMetricsInput {
        run_id: 7,
        pair_run_id: 9,
    };
    let mut db = database();
    db.host.clear();

    assert!(matches!(
        validate_request(&input, &db),
        Err(ActionError {
            code: "invalid_configuration",
            ..
        })
    ));
}
