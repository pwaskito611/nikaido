#![allow(clippy::expect_used)]

use session_evaluation_page::action::build_session_evaluation_page_action::{
    SessionEvaluationPageActionError, SessionEvaluationPageInput,
    build_session_evaluation_page_action,
};

const EMPTY_RESULT: &str = r#"{"initial_capital":1000,"results":[],"order_history":[]}"#;

fn input(
    result_json: &str,
    page: u32,
    page_size: u32,
    cluster_count: u32,
    selected_cluster: u32,
    output_capacity: usize,
) -> SessionEvaluationPageInput<'_> {
    SessionEvaluationPageInput {
        result_json,
        page,
        page_size,
        cluster_count,
        selected_cluster,
        output_capacity,
    }
}

#[test]
fn rejects_invalid_page_and_cluster_options() {
    for (page, page_size, cluster_count, selected_cluster) in
        [(0, 10, 0, 1), (1, 0, 0, 1), (1, 51, 0, 1), (1, 10, 2, 3)]
    {
        assert_eq!(
            build_session_evaluation_page_action(&input(
                EMPTY_RESULT,
                page,
                page_size,
                cluster_count,
                selected_cluster,
                100_000,
            )),
            Err(SessionEvaluationPageActionError::InvalidArgument)
        );
    }
}

#[test]
fn preserves_required_size_when_output_capacity_is_too_small() {
    let output = build_session_evaluation_page_action(&input(EMPTY_RESULT, 1, 10, 0, 1, 100_000))
        .expect("valid page");

    assert_eq!(
        build_session_evaluation_page_action(
            &input(EMPTY_RESULT, 1, 10, 0, 1, output.output_size,)
        ),
        Err(SessionEvaluationPageActionError::Overflow {
            required_size: output.output_size,
        })
    );
}

#[test]
fn rejects_an_empty_result_json_value() {
    assert_eq!(
        build_session_evaluation_page_action(&input("", 1, 10, 0, 1, 100_000)),
        Err(SessionEvaluationPageActionError::InvalidArgument)
    );
}
