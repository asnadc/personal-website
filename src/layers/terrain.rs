//! Terrain layers: parallax mountain silhouettes (far + near ridges with snowcaps).
//! Perspective street/coast ground layer will be added in Step 4.

use crate::color::{Abgr, scan_factor};
use crate::fb::Framebuffer;
use crate::math::{fast_sin, lerp_f, smoothstep};
use crate::scene::FrameCtx;

struct RidgeStyle {
    snow_lo: f32,
    snow_hi: f32,
    snow_mult: f32,
    snow_r: f32,
    snow_g: f32,
    snow_b: f32,
    val_r0: f32,
    val_rk: f32,
    cst_r0: f32,
    cst_rk: f32,
    alp_r0: f32,
    alp_rk: f32,
    val_g0: f32,
    val_gk: f32,
    cst_g0: f32,
    cst_gk: f32,
    alp_g0: f32,
    alp_gk: f32,
    val_b0: f32,
    val_bk: f32,
    cst_b0: f32,
    cst_bk: f32,
    alp_b0: f32,
    alp_bk: f32,
}

/// Frame-hoisted scene-blended ridge shading parameters.
struct RidgeColors {
    snow_lo: f32,
    snow_hi: f32,
    snow_mult: f32,
    snow_r: f32,
    snow_g: f32,
    snow_b: f32,
    r0: f32,
    rk: f32,
    g0: f32,
    gk: f32,
    b0: f32,
    bk: f32,
}

impl RidgeColors {
    fn from_style(c: &FrameCtx, st: &RidgeStyle) -> Self {
        Self {
            snow_lo: st.snow_lo,
            snow_hi: st.snow_hi,
            snow_mult: st.snow_mult,
            snow_r: st.snow_r,
            snow_g: st.snow_g,
            snow_b: st.snow_b,
            r0: c.scene_mix(st.val_r0, st.cst_r0, st.alp_r0),
            rk: c.scene_mix(st.val_rk, st.cst_rk, st.alp_rk),
            g0: c.scene_mix(st.val_g0, st.cst_g0, st.alp_g0),
            gk: c.scene_mix(st.val_gk, st.cst_gk, st.alp_gk),
            b0: c.scene_mix(st.val_b0, st.cst_b0, st.alp_b0),
            bk: c.scene_mix(st.val_bk, st.cst_bk, st.alp_bk),
        }
    }
}

struct MountainSpan {
    x: i32,
    top_y: i32,
    y_end: i32,
    denom: f32,
}

fn draw_mountain_span(c: &FrameCtx, fb: &mut Framebuffer, span: MountainSpan, rc: &RidgeColors) {
    let y_start = span.top_y.max(0);
    let y_end = span.y_end.min(c.h - 1);
    if y_start > y_end {
        return;
    }

    let inv_denom = 1.0 / span.denom;
    let snow_k = c.weights.alpine * rc.snow_mult;
    let has_snow = snow_k > 0.005;

    fb.for_each_col_px(span.x, y_start, y_end, |y, px| {
        let k = (y - span.top_y) as f32 * inv_denom;
        let mut r = rc.r0 + k * rc.rk;
        let mut g = rc.g0 + k * rc.gk;
        let mut b = rc.b0 + k * rc.bk;

        if has_snow {
            let snow = snow_k * (1.0 - smoothstep(rc.snow_lo, rc.snow_hi, k));
            r = lerp_f(r, rc.snow_r, snow);
            g = lerp_f(g, rc.snow_g, snow);
            b = lerp_f(b, rc.snow_b, snow);
        }

        let scan = scan_factor(y);
        *px = Abgr::from_scanned_rgb(r as i32, g as i32, b as i32, scan).0;
    });
}

const FAR_RIDGE: RidgeStyle = RidgeStyle {
    snow_lo: 0.18,
    snow_hi: 0.45,
    snow_mult: 1.0,
    snow_r: 175.0,
    snow_g: 215.0,
    snow_b: 235.0,
    val_r0: 4.0,
    val_rk: 6.0,
    cst_r0: 24.0,
    cst_rk: 16.0,
    alp_r0: 16.0,
    alp_rk: 14.0,
    val_g0: 26.0,
    val_gk: 24.0,
    cst_g0: 18.0,
    cst_gk: 14.0,
    alp_g0: 34.0,
    alp_gk: 24.0,
    val_b0: 54.0,
    val_bk: 36.0,
    cst_b0: 46.0,
    cst_bk: 24.0,
    alp_b0: 64.0,
    alp_bk: 34.0,
};

const NEAR_RIDGE: RidgeStyle = RidgeStyle {
    snow_lo: 0.12,
    snow_hi: 0.32,
    snow_mult: 0.8,
    snow_r: 150.0,
    snow_g: 198.0,
    snow_b: 224.0,
    val_r0: 3.0,
    val_rk: 4.0,
    cst_r0: 16.0,
    cst_rk: 10.0,
    alp_r0: 10.0,
    alp_rk: 10.0,
    val_g0: 18.0,
    val_gk: 14.0,
    cst_g0: 12.0,
    cst_gk: 10.0,
    alp_g0: 24.0,
    alp_gk: 18.0,
    val_b0: 34.0,
    val_bk: 22.0,
    cst_b0: 30.0,
    cst_bk: 16.0,
    alp_b0: 46.0,
    alp_bk: 24.0,
};

/// Layer 6: two parallax mountain ridges with Alpine snowcaps and Coast right-side masking.
pub fn draw_mountains(c: &FrameCtx, fb: &mut Framebuffer) {
    if c.world_vis <= 0.001 {
        return;
    }

    let far_col = RidgeColors::from_style(c, &FAR_RIDGE);
    let near_col = RidgeColors::from_style(c, &NEAR_RIDGE);

    let alp_far_boost = 1.0 + c.weights.alpine * 0.55;
    let alp_near_boost = 1.0 + c.weights.alpine * 0.35;
    let m_h_scale = lerp_f(1.0, c.sky_scale, 0.35);
    let coast_lo = c.w as f32 * 0.34375;
    let coast_hi = c.w as f32 * 0.625;

    for x in 0..c.w {
        let coast_mask = 1.0 - c.weights.coast * smoothstep(coast_lo, coast_hi, x as f32);
        let m_scale = c.world_vis * coast_mask * m_h_scale;
        if m_scale <= 0.02 {
            continue;
        }

        let fx = x as f32 * 0.022 + c.curve_drift * 0.45;
        let h_far = ((9.0
            + fast_sin(fx * 1.1) * 6.0
            + fast_sin(fx * 2.7 + 1.3) * 3.5
            + fast_sin(fx * 5.3 + 0.4) * 1.5)
            * alp_far_boost)
            .max(2.0);
        let top_far = c.horizon - (h_far * m_scale) as i32;

        let nx = x as f32 * 0.036 + c.curve_drift * 0.95 + 2.1;
        let h_near = ((5.5 + fast_sin(nx * 1.3) * 4.2 + fast_sin(nx * 3.1 + 2.0) * 2.2)
            * alp_near_boost)
            .max(1.5);
        let top_near = c.horizon - (h_near * m_scale) as i32;

        // Draw only the visible upper portion of the far ridge (no overdraw).
        let far_end = (top_near - 1).min(c.horizon);
        draw_mountain_span(
            c,
            fb,
            MountainSpan {
                x,
                top_y: top_far,
                y_end: far_end,
                denom: h_far * m_scale + 1.0,
            },
            &far_col,
        );
        draw_mountain_span(
            c,
            fb,
            MountainSpan {
                x,
                top_y: top_near,
                y_end: c.horizon,
                denom: h_near * m_scale + 1.0,
            },
            &near_col,
        );
    }
}
