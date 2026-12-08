use std::ffi::OsString;
use std::path::PathBuf;

#[derive(Debug)]
pub struct ActionArguments {
    pub execution_key: String,
    pub config_path: PathBuf,
}

#[derive(Debug, PartialEq, Eq)]
pub enum ParseActionArgumentsError {
    InvalidArguments,
    NonUtf8ExecutionKey,
}

pub fn parse_action_arguments(
    args: &[OsString],
) -> Result<ActionArguments, ParseActionArgumentsError> {
    let [key_flag, key_value, config_flag, config_path] = args else {
        return Err(ParseActionArgumentsError::InvalidArguments);
    };
    if key_flag != "--key" || config_flag != "--config" {
        return Err(ParseActionArgumentsError::InvalidArguments);
    }
    let execution_key = key_value
        .clone()
        .into_string()
        .map_err(|_| ParseActionArgumentsError::NonUtf8ExecutionKey)?;
    Ok(ActionArguments {
        execution_key,
        config_path: PathBuf::from(config_path),
    })
}
