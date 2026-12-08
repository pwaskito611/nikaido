use std::ffi::OsString;

#[derive(Debug, PartialEq, Eq)]
pub struct ActionArguments {
    pub execution_key: String,
    pub config_path: OsString,
}

#[derive(Debug, PartialEq, Eq)]
pub enum ParseActionArgumentsError {
    InvalidArguments,
    NonUtf8ExecutionKey,
}

pub fn parse_action_arguments(
    arguments: &[OsString],
) -> Result<ActionArguments, ParseActionArgumentsError> {
    if arguments.len() != 4
        || arguments.first().is_none_or(|argument| argument != "--key")
        || arguments
            .get(2)
            .is_none_or(|argument| argument != "--config")
    {
        return Err(ParseActionArgumentsError::InvalidArguments);
    }

    let execution_key = arguments
        .get(1)
        .and_then(|argument| argument.to_str())
        .ok_or(ParseActionArgumentsError::NonUtf8ExecutionKey)?
        .to_owned();
    let config_path = arguments
        .get(3)
        .cloned()
        .ok_or(ParseActionArgumentsError::InvalidArguments)?;

    Ok(ActionArguments {
        execution_key,
        config_path,
    })
}
