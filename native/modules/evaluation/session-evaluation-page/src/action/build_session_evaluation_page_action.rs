use crate::process::persisted_evaluation_page::{
    PageError, PageOptions, build_session_evaluation_page,
};

#[derive(Debug, PartialEq, Eq)]
pub enum SessionEvaluationPageActionError {
    InvalidArgument,
    InvalidEvaluation,
    Overflow { required_size: usize },
}

#[derive(Debug, PartialEq, Eq)]
pub struct SessionEvaluationPageInput<'a> {
    pub result_json: &'a str,
    pub page: u32,
    pub page_size: u32,
    pub cluster_count: u32,
    pub selected_cluster: u32,
    pub output_capacity: usize,
}

#[derive(Debug, PartialEq, Eq)]
pub struct SessionEvaluationPageOutput {
    pub json: String,
    pub output_size: usize,
}

pub fn build_session_evaluation_page_action(
    input: &SessionEvaluationPageInput<'_>,
) -> Result<SessionEvaluationPageOutput, SessionEvaluationPageActionError> {
    if input.result_json.is_empty()
        || input.page == 0
        || input.page_size == 0
        || input.page_size > 50
        || input.cluster_count > 10
        || (input.cluster_count != 0
            && (input.selected_cluster == 0 || input.selected_cluster > input.cluster_count))
    {
        return Err(SessionEvaluationPageActionError::InvalidArgument);
    }

    let options = PageOptions {
        page: input.page,
        page_size: input.page_size,
        cluster_count: input.cluster_count,
        selected_cluster: input.selected_cluster,
    };
    let json =
        build_session_evaluation_page(input.result_json, options).map_err(|error| match error {
            PageError::InvalidOptions => SessionEvaluationPageActionError::InvalidArgument,
            PageError::InvalidJson | PageError::InvalidEvaluation | PageError::Serialization => {
                SessionEvaluationPageActionError::InvalidEvaluation
            }
        })?;
    let output_size = json.len();

    if input.output_capacity <= output_size {
        return Err(SessionEvaluationPageActionError::Overflow {
            required_size: output_size,
        });
    }

    Ok(SessionEvaluationPageOutput { json, output_size })
}
