//! Pixel packing (little-endian ABGR for Canvas `ImageData`), Amiga-style
//! 4x4 Bayer dithering, scanline attenuation, and blending operations.

/// 4x4 Bayer matrix for subtle Amiga-style ordered dithering.
pub const BAYER: [[i8; 4]; 4] = [
    [-8, 0, -6, 2],
    [4, -4, 6, -2],
    [-5, 3, -7, 1],
    [7, -1, 5, -3],
];

/// Return the 4-element Bayer dithering row for scanline `y` without indexing.
#[inline]
pub const fn bayer_row(y: i32) -> [i8; 4] {
    match y & 3 {
        0 => [-8, 0, -6, 2],
        1 => [4, -4, 6, -2],
        2 => [-5, 3, -7, 1],
        _ => [7, -1, 5, -3],
    }
}

/// Unpacked signed RGB triplet used by lighting and shading passes.
#[derive(Copy, Clone, Debug, Default, PartialEq, Eq)]
pub struct Rgb {
    pub r: i32,
    pub g: i32,
    pub b: i32,
}

impl Rgb {
    #[inline]
    pub const fn new(r: i32, g: i32, b: i32) -> Self {
        Self { r, g, b }
    }
}

/// Packed 32-bit little-endian ABGR pixel (`0xFFBBGGRR`).
#[derive(Copy, Clone, Debug, Default, PartialEq, Eq)]
#[repr(transparent)]
pub struct Abgr(pub u32);

#[inline]
pub const fn clamp255(v: i32) -> u8 {
    if v < 0 {
        0
    } else if v > 255 {
        255
    } else {
        v as u8
    }
}

/// Scale channel by scanline factor (`7` on odd rows, `8` on even rows)
/// without shifting negative values.
#[inline]
pub const fn apply_scan(v: i32, scan: i32) -> i32 {
    if v <= 0 { 0 } else { (v * scan) >> 3 }
}

/// Scanline multiplier for row `y`: 7/8 (~87.5%) on odd lines, 8/8 on even.
#[inline]
pub const fn scan_factor(y: i32) -> i32 {
    if (y & 1) != 0 { 7 } else { 8 }
}

impl Abgr {
    #[inline]
    pub const fn from_rgb(r: i32, g: i32, b: i32) -> Self {
        let px = 0xFF00_0000u32
            | ((clamp255(b) as u32) << 16)
            | ((clamp255(g) as u32) << 8)
            | (clamp255(r) as u32);
        Self(px)
    }

    #[inline]
    pub const fn from_scanned_rgb(r: i32, g: i32, b: i32, scan: i32) -> Self {
        Self::from_rgb(
            apply_scan(r, scan),
            apply_scan(g, scan),
            apply_scan(b, scan),
        )
    }

    #[inline]
    pub const fn blend_add(self, ar: i32, ag: i32, ab: i32) -> Self {
        let p = self.0;
        let r = (p & 0xFF) as i32 + ar;
        let g = ((p >> 8) & 0xFF) as i32 + ag;
        let b = ((p >> 16) & 0xFF) as i32 + ab;
        Self::from_rgb(r, g, b)
    }

    #[inline]
    pub fn blend_alpha(self, sr: i32, sg: i32, sb: i32, mut a: f32) -> Self {
        if a > 1.0 {
            a = 1.0;
        }
        let p = self.0;
        let dr = (p & 0xFF) as i32;
        let dg = ((p >> 8) & 0xFF) as i32;
        let db = ((p >> 16) & 0xFF) as i32;
        let r = (dr as f32 + (sr - dr) as f32 * a) as i32;
        let g = (dg as f32 + (sg - dg) as f32 * a) as i32;
        let b = (db as f32 + (sb - db) as f32 * a) as i32;
        Self::from_rgb(r, g, b)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn abgr_packing_and_clamping() {
        assert_eq!(Abgr::from_rgb(0x12, 0x34, 0x56).0, 0xFF56_3412);
        assert_eq!(Abgr::from_rgb(-50, 300, 128).0, 0xFF80_FF00);
    }

    #[test]
    fn scanline_attenuation_matches_c99() {
        assert_eq!(apply_scan(-10, 7), 0);
        assert_eq!(apply_scan(0, 7), 0);
        assert_eq!(apply_scan(255, 8), 255);
        assert_eq!(apply_scan(255, 7), (255 * 7) >> 3);
        assert_eq!(scan_factor(0), 8);
        assert_eq!(scan_factor(1), 7);
        assert_eq!(Some(bayer_row(0)), BAYER.first().copied());
        assert_eq!(Some(bayer_row(5)), BAYER.get(1).copied());
    }

    #[test]
    fn additive_and_alpha_blending() {
        let base = Abgr::from_rgb(100, 200, 50);
        assert_eq!(base.blend_add(200, 100, -80), Abgr::from_rgb(255, 255, 0));
        assert_eq!(
            base.blend_alpha(200, 100, 150, 0.5),
            Abgr::from_rgb(150, 150, 100)
        );
    }
}
