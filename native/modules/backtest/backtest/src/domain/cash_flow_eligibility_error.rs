#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CashFlowEligibilityError {
    InvalidArgument,
    InvalidValue,
    Overflow,
}
