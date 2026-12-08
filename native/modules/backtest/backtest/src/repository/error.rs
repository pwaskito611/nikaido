#[derive(Debug)]
pub enum RepositoryError {
    Database(sqlx::Error),
    InvalidQueryParameters(&'static str),
    RecordNotFound(&'static str),
    InvalidContractSpecification(&'static str),
    NoMarketData(&'static str),
    InvalidTimestamp(&'static str),
    InvalidResult(&'static str),
    NumericOverflow(&'static str),
    TransactionState(&'static str),
}

impl From<sqlx::Error> for RepositoryError {
    fn from(error: sqlx::Error) -> Self {
        Self::Database(error)
    }
}

#[cfg(test)]
mod tests {
    use super::RepositoryError;

    #[test]
    fn wraps_database_errors_without_changing_the_variant() {
        assert!(matches!(
            RepositoryError::from(sqlx::Error::RowNotFound),
            RepositoryError::Database(sqlx::Error::RowNotFound)
        ));
    }
}
