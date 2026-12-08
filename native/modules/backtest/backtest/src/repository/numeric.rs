//! Fixed-point conversion for the persistence boundary.
//!
//! Rust has no `TryFrom<f64> for i64`; the only conversion is `as i64`. We
//! bound-check first, then perform the one unavoidable cast. This module is
//! the single allowed `as` for f64 -> i64 in the project.

use crate::repo::error::RepositoryError;

/// Fixed-point scale for price, quantity, and money (standard §6).
pub const SCALE: i64 = 100_000_000;

/// Convert a database `f64` to fixed-point `i64`.
///
/// Rounds half-away-from-zero, matching `f64::round`. Rejects non-finite
/// values and values outside `i64` range with a typed error; never saturates
/// or wraps.
#[allow(clippy::cast_possible_truncation, clippy::cast_sign_loss)]
pub fn to_fixed(value: f64, field: &'static str) -> Result<i64, RepositoryError> {
    // Step: scale into the integer range, bounded so the cast is defined.
    let scaled = value * (SCALE as f64);
    if !scaled.is_finite() {
        return Err(RepositoryError::InvalidContractSpecification(field));
    }
    if scaled > (i64::MAX as f64) || scaled < (i64::MIN as f64) {
        return Err(RepositoryError::NumericOverflow(field));
    }
    // Step: round half-away-from-zero and narrow to i64.
    Ok(scaled.round() as i64)
}

/// Convert a nullable DB `f64` to nullable fixed-point `i64`.
pub fn optional_to_fixed(
    value: Option<f64>,
    field: &'static str,
) -> Result<Option<i64>, RepositoryError> {
    value.map(|v| to_fixed(v, field)).transpose()
}

/// Validate that a required positive contract value is present and finite.
/// Returns the raw `f64`; the caller converts to fixed-point at the field
/// that needs it (so `tick_size` can be `Price` and `tick_value` `Money`).
pub fn required_positive_f64(
    value: Option<f64>,
    field: &'static str,
) -> Result<f64, RepositoryError> {
    match value {
        Some(v) if v.is_finite() && v > 0.0 => Ok(v),
        _ => Err(RepositoryError::InvalidContractSpecification(field)),
    }
}

#[cfg(test)]
mod tests {
    use super::{optional_to_fixed, required_positive_f64, to_fixed};
    use crate::repo::error::RepositoryError;

    #[test]
    fn fixed_conversion_rounds_signed_values_and_preserves_nulls() {
        assert!(matches!(to_fixed(1.25, "price"), Ok(value) if value == 125_000_000));
        assert!(matches!(to_fixed(-1.25, "price"), Ok(value) if value == -125_000_000));
        assert!(matches!(optional_to_fixed(None, "price"), Ok(None)));
        assert!(matches!(
            optional_to_fixed(Some(0.5), "price"),
            Ok(Some(value)) if value == 50_000_000
        ));
    }

    #[test]
    fn rejects_non_finite_values_and_non_positive_contract_values() {
        assert!(matches!(
            to_fixed(f64::NAN, "price"),
            Err(RepositoryError::InvalidContractSpecification("price"))
        ));
        assert!(matches!(
            required_positive_f64(Some(0.0), "tick size"),
            Err(RepositoryError::InvalidContractSpecification("tick size"))
        ));
    }
}
