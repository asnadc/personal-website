//! Adaptive static framebuffer and panic-free drawing primitives.
//!
//! `Framebuffer::zeroed()` initializes every field to zero so a static `Engine`
//! lives entirely in `.bss` (0 bytes in the `.wasm` data section).

use crate::color::{Abgr, scan_factor};
use crate::math::{clamp_i, round_i, sqrt_f};

pub const BASE_W: i32 = 320;
pub const BASE_H: i32 = 180;
pub const BASE_HORIZON: i32 = 104;
pub const BASE_GROUND_H: f32 = (BASE_H - BASE_HORIZON) as f32;
pub const BASE_PIXELS: i32 = BASE_W * BASE_H;

pub const MAX_W: i32 = 320;
pub const MAX_H: i32 = 420;
pub const MAX_PIXELS: usize = 65_536;

pub struct Framebuffer {
    w: i32,
    h: i32,
    ready: bool,
    pixels: [u32; MAX_PIXELS],
}

impl Default for Framebuffer {
    fn default() -> Self {
        Self::new()
    }
}

impl Framebuffer {
    pub const fn new() -> Self {
        Self {
            w: BASE_W,
            h: BASE_H,
            ready: false,
            pixels: [0; MAX_PIXELS],
        }
    }

    /// All-zero constructor for static `.bss` placement in WebAssembly.
    pub const fn zeroed() -> Self {
        Self {
            w: 0,
            h: 0,
            ready: false,
            pixels: [0; MAX_PIXELS],
        }
    }

    /// Populate default 320x180 dimensions if constructed via `zeroed()` and
    /// ticked before the first `resize()` call.
    #[inline]
    pub fn ensure_dims(&mut self) {
        if self.w == 0 || self.h == 0 {
            self.w = BASE_W;
            self.h = BASE_H;
        }
    }

    #[inline]
    pub const fn width(&self) -> i32 {
        self.w
    }

    #[inline]
    pub const fn height(&self) -> i32 {
        self.h
    }

    #[inline]
    pub const fn packed_dims(&self) -> u32 {
        ((self.w as u32) << 16) | (self.h as u32)
    }

    #[inline]
    pub fn as_mut_ptr(&mut self) -> *mut u32 {
        self.pixels.as_mut_ptr()
    }

    #[inline]
    pub fn as_slice(&self) -> &[u32] {
        let len = (self.w as usize) * (self.h as usize);
        self.pixels.get(..len).unwrap_or(&[])
    }

    #[inline]
    pub fn clear(&mut self) {
        self.pixels.fill(0);
    }

    /// Recompute portrait-aware framebuffer dimensions with mobile chrome hysteresis.
    /// Returns `(packed_dims, dims_changed)`.
    pub fn resize(&mut self, vw: i32, vh: i32) -> (u32, bool) {
        let vw = vw.max(1);
        let vh = vh.max(1);
        let aspect = vw as f32 / vh as f32;
        let mut w = BASE_W;
        let mut h = BASE_H;
        if aspect < BASE_W as f32 / BASE_H as f32 {
            // Keep total pixel count near BASE_PIXELS on portrait displays.
            w = clamp_i(round_i(sqrt_f(BASE_PIXELS as f32 * aspect)), 128, MAX_W);
            h = round_i(w as f32 / aspect);
            if h > MAX_H {
                h = MAX_H;
                w = clamp_i(round_i(h as f32 * aspect), 64, MAX_W);
            }
            w &= !1;
            h &= !1;
        }
        if w < 64 || h < 64 || w > MAX_W || h > MAX_H || w * h > MAX_PIXELS as i32 {
            w = BASE_W;
            h = BASE_H;
        }
        // Absorb small mobile browser chrome height shifts without reallocating canvas.
        if self.ready && w.abs_diff(self.w) <= 8 && h.abs_diff(self.h) <= 16 {
            return (self.packed_dims(), false);
        }
        let changed = w != self.w || h != self.h;
        if changed {
            self.w = w;
            self.h = h;
        }
        self.ready = true;
        (self.packed_dims(), changed)
    }

    #[inline]
    pub fn row_mut(&mut self, y: i32) -> Option<&mut [u32]> {
        if y < 0 || y >= self.h {
            return None;
        }
        let start = (y * self.w) as usize;
        let end = start + self.w as usize;
        self.pixels.get_mut(start..end)
    }

    /// Visit column `x` from `y_start..=y_end` (inclusive, clamped to bounds)
    /// without indexing panics or `step_by` assertions.
    #[inline]
    pub fn for_each_col_px<F>(&mut self, x: i32, y_start: i32, y_end: i32, mut f: F)
    where
        F: FnMut(i32, &mut u32),
    {
        if x < 0 || x >= self.w {
            return;
        }
        let y0 = y_start.max(0);
        let y1 = y_end.min(self.h - 1);
        if y0 > y1 {
            return;
        }
        let stride = self.w as usize;
        let mut idx = (y0 * self.w + x) as usize;
        for y in y0..=y1 {
            if let Some(px) = self.pixels.get_mut(idx) {
                f(y, px);
            }
            idx += stride;
        }
    }

    pub fn put_px(&mut self, x: i32, y: i32, r: i32, g: i32, b: i32) {
        if x < 0 || x >= self.w || y < 0 || y >= self.h {
            return;
        }
        let scan = scan_factor(y);
        let idx = (y * self.w + x) as usize;
        if let Some(slot) = self.pixels.get_mut(idx) {
            *slot = Abgr::from_scanned_rgb(r, g, b, scan).0;
        }
    }

    pub fn blend_add(&mut self, x: i32, y: i32, ar: i32, ag: i32, ab: i32) {
        if x < 0 || x >= self.w || y < 0 || y >= self.h {
            return;
        }
        let idx = (y * self.w + x) as usize;
        if let Some(slot) = self.pixels.get_mut(idx) {
            *slot = Abgr(*slot).blend_add(ar, ag, ab).0;
        }
    }

    pub fn blend_alpha(&mut self, x: i32, y: i32, sr: i32, sg: i32, sb: i32, a: f32) {
        if x < 0 || x >= self.w || y < 0 || y >= self.h || a <= 0.0 || a.is_nan() {
            return;
        }
        let idx = (y * self.w + x) as usize;
        if let Some(slot) = self.pixels.get_mut(idx) {
            *slot = Abgr(*slot).blend_alpha(sr, sg, sb, a).0;
        }
    }

    pub fn draw_hline(&mut self, mut x0: i32, mut x1: i32, y: i32, r: i32, g: i32, b: i32) {
        if y < 0 || y >= self.h {
            return;
        }
        if x0 > x1 {
            core::mem::swap(&mut x0, &mut x1);
        }
        if x1 < 0 || x0 >= self.w {
            return;
        }
        let row_off = (y * self.w) as usize;
        let start = row_off + x0.max(0) as usize;
        let end = row_off + x1.min(self.w - 1) as usize;
        let scan = scan_factor(y);
        let col = Abgr::from_scanned_rgb(r, g, b, scan).0;
        if let Some(span) = self.pixels.get_mut(start..=end) {
            span.fill(col);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn resize_matches_c99_oracle() {
        let cases: [(i32, i32, i32, i32); 7] = [
            (1920, 1080, 320, 180),
            (2560, 1080, 320, 180),
            (800, 800, 240, 240),
            (390, 844, 162, 352),
            (200, 1000, 84, 420),
            (1, 1, 240, 240),
            (0, -5, 240, 240),
        ];
        for (vw, vh, exp_w, exp_h) in cases {
            let mut fb = Framebuffer::new();
            let (packed, _) = fb.resize(vw, vh);
            assert_eq!(packed >> 16, exp_w as u32, "width mismatch for ({vw},{vh})");
            assert_eq!(
                packed & 0xFFFF,
                exp_h as u32,
                "height mismatch for ({vw},{vh})"
            );
            assert_eq!(fb.width(), exp_w);
            assert_eq!(fb.height(), exp_h);
        }
    }

    #[test]
    fn resize_hysteresis_matches_c99_oracle() {
        let mut fb = Framebuffer::zeroed();
        let (p1, c1) = fb.resize(390, 844);
        assert_eq!((p1 >> 16, p1 & 0xFFFF, c1), (162, 352, true));

        let (p2, c2) = fb.resize(390, 820);
        assert_eq!((p2 >> 16, p2 & 0xFFFF, c2), (162, 352, false));

        let (p3, c3) = fb.resize(390, 600);
        assert_eq!((p3 >> 16, p3 & 0xFFFF, c3), (192, 296, true));
    }

    #[test]
    fn drawing_primitives_clip_and_scanline() {
        let mut fb = Framebuffer::new();
        // Out-of-bounds calls are no-ops.
        fb.put_px(-1, 0, 255, 255, 255);
        fb.put_px(BASE_W, 0, 255, 255, 255);
        fb.blend_add(0, -1, 10, 10, 10);
        fb.blend_alpha(0, BASE_H, 10, 10, 10, 0.5);

        // Even row: full intensity. Odd row: 7/8 scanline attenuation.
        fb.put_px(2, 0, 160, 80, 40);
        fb.put_px(2, 1, 160, 80, 40);
        assert_eq!(
            fb.as_slice().get(2).copied(),
            Some(Abgr::from_rgb(160, 80, 40).0)
        );
        assert_eq!(
            fb.as_slice().get((BASE_W + 2) as usize).copied(),
            Some(Abgr::from_rgb(140, 70, 35).0)
        );

        // Reversed and clipped horizontal line.
        fb.draw_hline(4, -3, 0, 80, 40, 20);
        let expected = Abgr::from_rgb(80, 40, 20).0;
        assert_eq!(fb.as_slice().first().copied(), Some(expected));
        assert_eq!(fb.as_slice().get(4).copied(), Some(expected));
        assert_eq!(fb.as_slice().get(5).copied(), Some(0));

        // Additive and alpha blends.
        fb.blend_add(0, 0, 20, 10, 5);
        assert_eq!(
            fb.as_slice().first().copied(),
            Some(Abgr::from_rgb(100, 50, 25).0)
        );
        fb.blend_alpha(0, 0, 200, 150, 125, 0.5);
        assert_eq!(
            fb.as_slice().first().copied(),
            Some(Abgr::from_rgb(150, 100, 75).0)
        );
    }
}
