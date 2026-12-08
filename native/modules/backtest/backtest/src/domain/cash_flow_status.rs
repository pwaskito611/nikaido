#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CashFlowStatus {
    Declared,
    Confirmed,
    Other,
}
