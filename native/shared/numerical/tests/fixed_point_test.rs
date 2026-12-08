#![allow(clippy::unwrap_used)]

use numerical::fixed_point::{FixedPointError, Money, Price, Quantity, SCALE, multiply};

#[test]
fn converts_f64_to_scaled_raw() {
    assert_eq!(Price::from_f64(1.5).unwrap().raw(), 150_000_000);
    assert_eq!(Money::from_f64(-2.25).unwrap().raw(), -225_000_000);
    assert_eq!(Quantity::from_f64(0.0).unwrap().raw(), 0);
}

#[test]
fn rejects_non_finite_values() {
    assert_eq!(Price::from_f64(f64::NAN), Err(FixedPointError::InvalidValue));
    assert_eq!(
        Price::from_f64(f64::INFINITY),
        Err(FixedPointError::InvalidValue)
    );
}

#[test]
fn rejects_values_outside_i64_range() {
    assert_eq!(Price::from_f64(1.0e12), Err(FixedPointError::Overflow));
    assert_eq!(Price::from_f64(f64::MAX), Err(FixedPointError::Overflow));
}

#[test]
fn multiplies_with_scale_removed() {
    let price = Price::from_raw(2 * SCALE);
    let quantity = Quantity::from_raw(3 * SCALE);

    assert_eq!(multiply(price, quantity).unwrap().raw(), 6 * SCALE);
}

#[test]
fn rounds_positive_halfway_away_from_zero() {
    // 0.5e-8 * 1 = half of one raw unit.
    let product = multiply(Price::from_raw(1), Quantity::from_raw(SCALE / 2)).unwrap();

    assert_eq!(product.raw(), 1);
}

#[test]
fn rounds_negative_halfway_away_from_zero() {
    let product = multiply(Price::from_raw(-1), Quantity::from_raw(SCALE / 2)).unwrap();

    assert_eq!(product.raw(), -1);
}

#[test]
fn reports_multiplication_overflow() {
    let result = multiply(Price::from_raw(i64::MAX), Quantity::from_raw(i64::MAX));

    assert_eq!(result, Err(FixedPointError::Overflow));
}

#[test]
fn checked_negation_rejects_minimum() {
    assert_eq!(
        Money::from_raw(i64::MIN).checked_neg(),
        Err(FixedPointError::Overflow)
    );
}
