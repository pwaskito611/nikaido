#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CashFlowAmountError {
    InvalidInput,
    Overflow,
}
