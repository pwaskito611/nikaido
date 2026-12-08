//! Signed fixed-point newtypes (scale 1e8) and the arithmetic shared by services.

/// Fixed-point scale shared by price, quantity, and money.
pub const SCALE: i64 = 100_000_000;

const FRACTIONAL_DIGITS: usize = 8;
const SCALE_F64: f64 = 100_000_000.0;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum FixedPointError {
    InvalidValue,
    Overflow,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct Price(i64);

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct Quantity(i64);

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct Money(i64);

impl Price {
    pub const fn from_raw(raw: i64) -> Self {
        Self(raw)
    }

    pub const fn raw(self) -> i64 {
        self.0
    }

    pub fn from_f64(value: f64) -> Result<Self, FixedPointError> {
        convert_f64_to_raw(value).map(Self)
    }
}

impl Quantity {
    pub const fn from_raw(raw: i64) -> Self {
        Self(raw)
    }

    pub const fn raw(self) -> i64 {
        self.0
    }

    pub fn from_f64(value: f64) -> Result<Self, FixedPointError> {
        convert_f64_to_raw(value).map(Self)
    }
}

impl Money {
    pub const ZERO: Self = Self(0);

    pub const fn from_raw(raw: i64) -> Self {
        Self(raw)
    }

    pub const fn raw(self) -> i64 {
        self.0
    }

    pub fn from_f64(value: f64) -> Result<Self, FixedPointError> {
        convert_f64_to_raw(value).map(Self)
    }

    pub fn checked_add(self, other: Self) -> Result<Self, FixedPointError> {
        self.0
            .checked_add(other.0)
            .map(Self)
            .ok_or(FixedPointError::Overflow)
    }

    pub fn checked_neg(self) -> Result<Self, FixedPointError> {
        self.0
            .checked_neg()
            .map(Self)
            .ok_or(FixedPointError::Overflow)
    }

    /// Presentation-boundary conversion; never use inside the computation path.
    #[allow(
        clippy::cast_precision_loss,
        reason = "presentation boundary: fixed-point raw value to f64"
    )]
    pub fn to_f64(self) -> f64 {
        self.0 as f64 / SCALE_F64
    }
}

/// Multiplies a price by a quantity into money, rounding half away from zero.
pub fn multiply(price: Price, quantity: Quantity) -> Result<Money, FixedPointError> {
    // Multiply in i128 so the scaled product cannot overflow before narrowing.
    let product = i128::from(price.raw())
        .checked_mul(i128::from(quantity.raw()))
        .ok_or(FixedPointError::Overflow)?;

    // Remove the extra scale factor, rounding half away from zero.
    let scaled = divide_round_half_away(product, i128::from(SCALE))?;

    // Narrow back to i64 and reject values outside the representable range.
    let raw = i64::try_from(scaled).map_err(|_| FixedPointError::Overflow)?;

    Ok(Money(raw))
}

fn divide_round_half_away(numerator: i128, divisor: i128) -> Result<i128, FixedPointError> {
    // Split the division into a truncated quotient and its remainder.
    let quotient = numerator
        .checked_div(divisor)
        .ok_or(FixedPointError::Overflow)?;
    let remainder = numerator
        .checked_rem(divisor)
        .ok_or(FixedPointError::Overflow)?;

    // Compare twice the remainder with the divisor to detect ties and larger.
    let twice_remainder = remainder
        .checked_abs()
        .and_then(|value| value.checked_mul(2))
        .ok_or(FixedPointError::Overflow)?;
    let divisor_magnitude = divisor.checked_abs().ok_or(FixedPointError::Overflow)?;

    if twice_remainder < divisor_magnitude {
        return Ok(quotient);
    }

    // Round ties and larger remainders away from zero.
    let step = if (numerator < 0) != (divisor < 0) { -1 } else { 1 };

    quotient.checked_add(step).ok_or(FixedPointError::Overflow)
}

fn convert_f64_to_raw(value: f64) -> Result<i64, FixedPointError> {
    // Reject non-finite values before formatting.
    if !value.is_finite() {
        return Err(FixedPointError::InvalidValue);
    }

    // Render the exact decimal expansion rounded to the fixed scale.
    let text = format!("{:.*}", FRACTIONAL_DIGITS, value);

    parse_decimal(&text)
}

fn parse_decimal(text: &str) -> Result<i64, FixedPointError> {
    // Split the sign, integer digits, and fractional digits.
    let (negative, unsigned) = match text.strip_prefix('-') {
        Some(rest) => (true, rest),
        None => (false, text),
    };
    let (integer_digits, fraction_digits) = unsigned
        .split_once('.')
        .ok_or(FixedPointError::InvalidValue)?;

    if fraction_digits.len() != FRACTIONAL_DIGITS {
        return Err(FixedPointError::InvalidValue);
    }

    // Accumulate integer then fractional digits; the fixed scale makes this raw.
    let mut magnitude: i128 = 0;

    for digit_char in integer_digits.chars().chain(fraction_digits.chars()) {
        let digit = digit_char
            .to_digit(10)
            .ok_or(FixedPointError::InvalidValue)?;

        magnitude = magnitude
            .checked_mul(10)
            .and_then(|current| current.checked_add(i128::from(digit)))
            .ok_or(FixedPointError::Overflow)?;
    }

    // Apply the sign and narrow into the representable i64 range.
    let signed = if negative { -magnitude } else { magnitude };

    i64::try_from(signed).map_err(|_| FixedPointError::Overflow)
}
