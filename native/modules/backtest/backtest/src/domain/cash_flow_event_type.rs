#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CashFlowEventType {
    Unknown,
    DividendAdjustment,
    Other,
}
