#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum VolumeType {
    Unavailable,
    Traded,
    Tick,
    Other,
}
