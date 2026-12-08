#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DynamicSlippageError {
    InvalidInput,
    InvalidCandleRange,
    InvalidVolume,
    InvalidSpread,
    UnsupportedVolume,
    Overflow,
}
