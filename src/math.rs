//! Freestanding math primitives matching the v1.0.0 C99 engine without `libm`.
//!
//! All helpers are panic-free so LLVM/LTO eliminates `core::panicking` and
//! `core::fmt` entirely from the final `wasm32v1-none` binary.

#[inline]
pub fn floor_i(x: f32) -> i32 {
    let i = x as i32;
    if x < i as f32 { i - 1 } else { i }
}

#[inline]
pub fn round_i(x: f32) -> i32 {
    floor_i(x + 0.5)
}

/// Panic-free integer clamp avoiding `Ord::clamp` assertions.
#[inline]
pub const fn clamp_i(x: i32, lo: i32, hi: i32) -> i32 {
    if x < lo {
        lo
    } else if x > hi {
        hi
    } else {
        x
    }
}

/// Panic-free float clamp matching C99 `x < lo ? lo : (x > hi ? hi : x)`.
/// Unlike `f32::clamp`, this never emits a panic branch for `lo > hi`.
#[inline]
pub const fn clamp_f(x: f32, lo: f32, hi: f32) -> f32 {
    if x < lo {
        lo
    } else if x > hi {
        hi
    } else {
        x
    }
}

#[inline]
pub const fn lerp_f(a: f32, b: f32, t: f32) -> f32 {
    a + (b - a) * t
}

#[inline]
pub fn wrap_f(x: f32, period: f32) -> f32 {
    x - period * (floor_i(x / period) as f32)
}

#[inline]
pub const fn smoothstep(edge0: f32, edge1: f32, x: f32) -> f32 {
    let u = clamp_f((x - edge0) / (edge1 - edge0), 0.0, 1.0);
    u * u * (3.0 - 2.0 * u)
}

/// IEEE-754 half-exponent initial guess + 4 Newton-Raphson iterations.
/// Converges to the exact same f32 bit pattern as the 16-iteration C99 loop
/// with 4x fewer floating-point divisions and zero `unsafe`.
#[inline]
pub const fn sqrt_f(x: f32) -> f32 {
    if x <= 0.0 || x.is_nan() {
        return 0.0;
    }
    let mut g = f32::from_bits((x.to_bits() >> 1) + 0x1fc0_0000);
    g = 0.5 * (g + x / g);
    g = 0.5 * (g + x / g);
    g = 0.5 * (g + x / g);
    0.5 * (g + x / g)
}

/// Fast parabolic sine approximation with range reduction to `[-pi, pi]`.
#[inline]
pub fn fast_sin(mut x: f32) -> f32 {
    const TWO_PI: f32 = core::f32::consts::TAU;
    const INV_TWO_PI: f32 = 0.159_154_94_f32;
    let half = if x >= 0.0 { 0.5 } else { -0.5 };
    x -= TWO_PI * ((x * INV_TWO_PI + half) as i32 as f32);
    let ax = x.abs();
    let y = (1.273_239_5 * x) - (0.405_284_73 * x * ax);
    let ay = y.abs();
    0.225 * (y * ay - y) + y
}

#[inline]
pub const fn hash_u32(mut x: u32) -> u32 {
    x ^= x >> 16;
    x = x.wrapping_mul(0x7feb_352d);
    x ^= x >> 15;
    x = x.wrapping_mul(0x846c_a68b);
    x ^= x >> 16;
    x
}

#[inline]
pub const fn hash_f(seed: u32) -> f32 {
    (hash_u32(seed) & 0xFFFF) as f32 / 65535.0
}

#[inline]
pub const fn depth_fog(depth: f32) -> f32 {
    1.0 / (1.0 + depth * depth * 0.015)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fast_sin_matches_c99_oracle_bits() {
        let cases: [(f32, u32); 7] = [
            (0.0, 0x0000_0000),
            (0.5, 0x3ef5_6a9a),
            (core::f32::consts::FRAC_PI_2, 0x3f7f_fffe),
            (core::f32::consts::PI, 0x34c6_6668),
            (-2.3, 0xbf3f_17b5),
            (100.0, 0xbf01_a343),
            (-1000.5, 0xbf7e_cc43),
        ];
        for (x, expected_bits) in cases {
            assert_eq!(
                fast_sin(x).to_bits(),
                expected_bits,
                "fast_sin({x}) bit mismatch"
            );
        }
    }

    #[test]
    fn sqrt_f_matches_c99_oracle_bits() {
        let cases: [(f32, u32); 7] = [
            (-1.0, 0x0000_0000),
            (0.0, 0x0000_0000),
            (0.25, 0x3f00_0000),
            (1.0, 0x3f80_0000),
            (2.0, 0x3fb5_04f3),
            (57_600.0, 0x4370_0000),
            (12_345.678, 0x42de_38e3),
        ];
        for (x, expected_bits) in cases {
            assert_eq!(
                sqrt_f(x).to_bits(),
                expected_bits,
                "sqrt_f({x}) bit mismatch"
            );
        }
        assert_eq!(sqrt_f(f32::NAN).to_bits(), 0x0000_0000);
    }

    #[test]
    fn hash_u32_matches_c99_oracle() {
        let cases: [(u32, u32); 5] = [
            (0x0000_0000, 0x0000_0000),
            (0x0000_0001, 0x6889_90c0),
            (0x0000_002a, 0x1727_33c2),
            (0xdead_beef, 0xe628_c683),
            (0xffff_ffff, 0x6768_824a),
        ];
        for (input, expected) in cases {
            assert_eq!(
                hash_u32(input),
                expected,
                "hash_u32(0x{input:08x}) mismatch"
            );
        }
    }

    #[test]
    fn floor_round_clamp_wrap_and_smoothstep() {
        assert_eq!(floor_i(2.9), 2);
        assert_eq!(floor_i(-2.1), -3);
        assert_eq!(floor_i(-2.0), -2);
        assert_eq!(round_i(2.5), 3);
        assert_eq!(round_i(-2.6), -3);
        assert_eq!(clamp_i(-5, 0, 10), 0);
        assert_eq!(clamp_i(15, 0, 10), 10);
        assert_eq!(clamp_i(7, 0, 10), 7);
        assert!((wrap_f(46.5, 45.0) - 1.5).abs() < 1e-6);
        assert!((wrap_f(-1.5, 45.0) - 43.5).abs() < 1e-6);
        assert_eq!(smoothstep(10.0, 20.0, 5.0), 0.0);
        assert_eq!(smoothstep(10.0, 20.0, 25.0), 1.0);
        assert_eq!(smoothstep(10.0, 20.0, 15.0), 0.5);
    }
}
