//! Closed set of envelope versions supported by this service.
//! Parsing the wire string happens in `kernel::config_input_parser`.

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum EnvelopeVersion {
    V1,
}
