//! Terrain layers: parallax mountain silhouettes (far + near ridges with
//! snowcaps) and curving perspective ground (cyber grid -> synchronized urban
//! street grid + coastal ocean reflection).

use crate::color::{Abgr, bayer_row, scan_factor};
use crate::fb::{BASE_GROUND_H, Framebuffer};
use crate::math::{depth_fog, fast_sin, floor_i, lerp_f, smoothstep};
use crate::scene::{BLOCK_SPACING, DEPTH_BASE, FrameCtx, GROUND_X_SCALE, TRAVEL_SPEED};

/// Compact `.rodata` ridge specification (integer RGB channels stored as `u8`).
struct RidgeStyle {
    snow_lo: f32,
    snow_hi: f32,
    snow_mult: f32,
    snow_r: u8,
    snow_g: u8,
    snow_b: u8,
    val_r0: u8,
    val_rk: u8,
    cst_r0: u8,
    cst_rk: u8,
    alp_r0: u8,
    alp_rk: u8,
    val_g0: u8,
    val_gk: u8,
    cst_g0: u8,
    cst_gk: u8,
    alp_g0: u8,
    alp_gk: u8,
    val_b0: u8,
    val_bk: u8,
    cst_b0: u8,
    cst_bk: u8,
    alp_b0: u8,
    alp_bk: u8,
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
            snow_r: f32::from(st.snow_r),
            snow_g: f32::from(st.snow_g),
            snow_b: f32::from(st.snow_b),
            r0: c.scene_mix(
                f32::from(st.val_r0),
                f32::from(st.cst_r0),
                f32::from(st.alp_r0),
            ),
            rk: c.scene_mix(
                f32::from(st.val_rk),
                f32::from(st.cst_rk),
                f32::from(st.alp_rk),
            ),
            g0: c.scene_mix(
                f32::from(st.val_g0),
                f32::from(st.cst_g0),
                f32::from(st.alp_g0),
            ),
            gk: c.scene_mix(
                f32::from(st.val_gk),
                f32::from(st.cst_gk),
                f32::from(st.alp_gk),
            ),
            b0: c.scene_mix(
                f32::from(st.val_b0),
                f32::from(st.cst_b0),
                f32::from(st.alp_b0),
            ),
            bk: c.scene_mix(
                f32::from(st.val_bk),
                f32::from(st.cst_bk),
                f32::from(st.alp_bk),
            ),
        }
    }
}

fn draw_mountain_span(
    c: &FrameCtx,
    fb: &mut Framebuffer,
    x: i32,
    top_y: i32,
    y_end: i32,
    denom: f32,
    rc: &RidgeColors,
) {
    let y_start = top_y.max(0);
    let y_end = y_end.min(c.h - 1);
    if y_start > y_end {
        return;
    }

    let inv_denom = 1.0 / denom;
    let snow_k = c.weights.alpine * rc.snow_mult;
    let has_snow = snow_k > 0.005;

    fb.for_each_col_px(x, y_start, y_end, |y, px| {
        let k = (y - top_y) as f32 * inv_denom;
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
    snow_r: 175,
    snow_g: 215,
    snow_b: 235,
    val_r0: 4,
    val_rk: 6,
    cst_r0: 24,
    cst_rk: 16,
    alp_r0: 16,
    alp_rk: 14,
    val_g0: 26,
    val_gk: 24,
    cst_g0: 18,
    cst_gk: 14,
    alp_g0: 34,
    alp_gk: 24,
    val_b0: 54,
    val_bk: 36,
    cst_b0: 46,
    cst_bk: 24,
    alp_b0: 64,
    alp_bk: 34,
};

const NEAR_RIDGE: RidgeStyle = RidgeStyle {
    snow_lo: 0.12,
    snow_hi: 0.32,
    snow_mult: 0.8,
    snow_r: 150,
    snow_g: 198,
    snow_b: 224,
    val_r0: 3,
    val_rk: 4,
    cst_r0: 16,
    cst_rk: 10,
    alp_r0: 10,
    alp_rk: 10,
    val_g0: 18,
    val_gk: 14,
    cst_g0: 12,
    cst_gk: 10,
    alp_g0: 24,
    alp_gk: 18,
    val_b0: 34,
    val_bk: 22,
    cst_b0: 30,
    cst_bk: 16,
    alp_b0: 46,
    alp_bk: 24,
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
        draw_mountain_span(c, fb, x, top_far, far_end, h_far * m_scale + 1.0, &far_col);
        draw_mountain_span(
            c,
            fb,
            x,
            top_near,
            c.horizon,
            h_near * m_scale + 1.0,
            &near_col,
        );
    }
}

/// Layer 8: curving perspective ground morphing from intro cyber grid into a
/// synchronized urban street grid and Sunset Coast shimmering ocean.
pub fn draw_ground(c: &FrameCtx, fb: &mut Framebuffer) {
    let sway = fast_sin(c.t * 0.4) * 1.4 * (1.0 - c.world_vis);
    let travel = c.journey_t * TRAVEL_SPEED;

    // Frame-invariant horizon glow palette.
    let hgr = c.scene_mix(22.0, 85.0, 32.0);
    let hgg = c.scene_mix(95.0, 46.0, 95.0);
    let hgb = c.scene_mix(145.0, 54.0, 145.0);

    // Frame-invariant scene road/edge/dash tint multipliers.
    let edge_tint_r = c.scene_mix(24.0, 185.0, 95.0);
    let edge_tint_g = c.scene_mix(155.0, 115.0, 215.0);
    let edge_tint_b = c.scene_mix(195.0, 95.0, 245.0);

    let dash_tint_r = c.scene_mix(18.0, 140.0, 70.0);
    let dash_tint_g = c.scene_mix(110.0, 90.0, 165.0);
    let dash_tint_b = c.scene_mix(150.0, 80.0, 200.0);

    let blend_cyber = c.world_vis < 1.0;
    let has_coast = c.weights.coast > 0.0;
    let depth_k = DEPTH_BASE * c.cam_scale;
    let hglow_k = 0.20 * (BASE_GROUND_H / c.ground_h);
    let inv_gnd_h = 1.0 / c.ground_h;
    let inv_ws2 = 1.0 / (c.w_scale * c.w_scale);
    let rip_amp = 7.0 * c.w_scale;
    let ocean_t = c.t * 2.4;

    for y in (c.horizon + 1)..c.h {
        let dy = (y - c.horizon) as f32;
        let norm_y = dy * inv_gnd_h;
        let inv_y = 1.0 - norm_y;
        let depth = depth_k / dy;
        let fog = depth_fog(depth * c.w_scale);
        let hglow = 1.0 / (1.0 + dy * hglow_k);

        let road_cx = c.road_center_x(inv_y);

        let gz = depth + travel;
        let cz = floor_i(gz);
        let fz = gz - cz as f32;
        let z_line = fz < 0.08 || fz > 0.92;
        let band = (floor_i(gz * 0.65) & 1) != 0;

        // Cross-street coordinates synchronized with draw_urban_blocks().
        let block_f = (gz - 0.55) * (1.0 / BLOCK_SPACING);
        let block_row = floor_i(block_f);
        let block_frac = block_f - block_row as f32;
        let dist_mod = (block_row + 1).rem_euclid(6);
        let is_cross_major = dist_mod == 0 && block_frac > 0.36 && block_frac < 0.72;
        let is_cross_minor =
            !is_cross_major && (block_row & 1) == 0 && block_frac > 0.45 && block_frac < 0.63;
        let is_cross_road = is_cross_major || is_cross_minor;
        let is_cross_mark = is_cross_major && block_frac > 0.52 && block_frac < 0.56;

        // Row-invariant highway & synchronized city surface palettes.
        let road_r = c.scene_mix(
            if band { 10.0 } else { 8.0 },
            if band { 24.0 } else { 20.0 },
            if band { 26.0 } else { 22.0 },
        );
        let road_g = c.scene_mix(
            if band { 24.0 } else { 20.0 },
            if band { 20.0 } else { 17.0 },
            if band { 42.0 } else { 36.0 },
        );
        let road_b = c.scene_mix(
            if band { 44.0 } else { 38.0 },
            if band { 38.0 } else { 33.0 },
            if band { 64.0 } else { 56.0 },
        );

        // Urban street tarmac (Valley), coastal avenue (Coast), heated service track (Alpine).
        let st_r = c.scene_mix(
            if band { 7.0 } else { 5.0 },
            if band { 20.0 } else { 17.0 },
            if band { 24.0 } else { 20.0 },
        );
        let st_g = c.scene_mix(
            if band { 18.0 } else { 15.0 },
            if band { 16.0 } else { 13.0 },
            if band { 40.0 } else { 35.0 },
        );
        let st_b = c.scene_mix(
            if band { 35.0 } else { 30.0 },
            if band { 32.0 } else { 28.0 },
            if band { 62.0 } else { 54.0 },
        );

        // Sidewalk / promenade curb bordering the highway.
        let sw_r = c.scene_mix(
            if band { 16.0 } else { 13.0 },
            if band { 44.0 } else { 38.0 },
            if band { 68.0 } else { 58.0 },
        );
        let sw_g = c.scene_mix(
            if band { 36.0 } else { 30.0 },
            if band { 30.0 } else { 25.0 },
            if band { 98.0 } else { 86.0 },
        );
        let sw_b = c.scene_mix(
            if band { 58.0 } else { 50.0 },
            if band { 48.0 } else { 42.0 },
            if band { 128.0 } else { 114.0 },
        );

        // Building lot / urban plaza slabs (subtle tonal contrast vs. streets).
        let lot_r = c.scene_mix(
            if band { 11.0 } else { 9.0 },
            if band { 36.0 } else { 30.0 },
            if band { 88.0 } else { 76.0 },
        );
        let lot_g = c.scene_mix(
            if band { 28.0 } else { 23.0 },
            if band { 26.0 } else { 21.0 },
            if band { 124.0 } else { 108.0 },
        );
        let lot_b = c.scene_mix(
            if band { 46.0 } else { 40.0 },
            if band { 42.0 } else { 35.0 },
            if band { 156.0 } else { 140.0 },
        );

        // Row-invariant fog-scaled road and lane markings.
        let edge_r = edge_tint_r * fog;
        let edge_g = edge_tint_g * fog;
        let edge_b = edge_tint_b * fog;
        let dash_r = dash_tint_r * fog;
        let dash_g = dash_tint_g * fog;
        let dash_b = dash_tint_b * fog;
        let curb_r = dash_r * 0.25;
        let curb_g = dash_g * 0.25;
        let curb_b = dash_b * 0.25;
        let lane_r = dash_r * 0.42;
        let lane_g = dash_g * 0.42;
        let lane_b = dash_b * 0.42;
        let cyb_r = 20.0 * fog;
        let cyb_g = 165.0 * fog;
        let cyb_b = 225.0 * fog;

        let wave_row = if has_coast {
            fast_sin(depth * 2.4 - c.t * 2.2)
        } else {
            0.0
        };
        let foam = 0.6 + 0.4 * wave_row;
        let foam_r = 65.0 + foam * 55.0;
        let foam_g = 75.0 + foam * 65.0;
        let foam_b = 95.0 + foam * 65.0;
        let ocean_phase = depth * 2.1 - ocean_t;

        let hg_add_r = (hglow * hgr) as i32;
        let hg_add_g = (hglow * hgg) as i32;
        let hg_add_b = (hglow * hgb) as i32;

        let sun_spec_k = (0.0022 + norm_y * 0.004) * inv_ws2;
        let wx_step = depth * GROUND_X_SCALE;
        let mut wx = -road_cx * wx_step + sway;

        let scan = scan_factor(y);
        let [bh0, bh1, bh2, bh3] = bayer_row(y).map(|v| ((i32::from(v) + 8) >> 1) - 4);

        if let Some(row) = fb.row_mut(y) {
            for (x, px) in row.iter_mut().enumerate() {
                let awx = wx.abs();
                let (sr, sg, sb) = if awx < 1.15 {
                    let mut r = road_r;
                    let mut g = road_g;
                    let mut b = road_b;
                    if awx > 1.02 {
                        r += edge_r;
                        g += edge_g;
                        b += edge_b;
                    } else if awx < 0.055 && band {
                        r += dash_r;
                        g += dash_g;
                        b += dash_b;
                    }
                    (r, g, b)
                } else {
                    // Land-side synchronized urban street grid.
                    let (mut lr, mut lg, mut lb) = if awx < 1.38 {
                        // Raised curb & pedestrian promenade.
                        let mut r = sw_r;
                        let mut g = sw_g;
                        let mut b = sw_b;
                        if awx < 1.20 {
                            r += curb_r;
                            g += curb_g;
                            b += curb_b;
                        }
                        (r, g, b)
                    } else {
                        let is_par_road =
                            awx < 1.60 || (awx > 2.52 && awx < 2.82) || (awx > 4.28 && awx < 4.62);
                        if is_par_road || is_cross_road {
                            let mut r = st_r;
                            let mut g = st_g;
                            let mut b = st_b;
                            let par_dash =
                                band && ((awx > 2.64 && awx < 2.70) || (awx > 4.42 && awx < 4.48));
                            let cross_dash =
                                is_cross_mark && !is_par_road && (((awx * 3.0) as i32 & 1) == 0);
                            if par_dash || cross_dash {
                                r += lane_r;
                                g += lane_g;
                                b += lane_b;
                            }
                            (r, g, b)
                        } else {
                            (lot_r, lot_g, lot_b)
                        }
                    };

                    // On Sunset Coast right side, blend smoothly into shoreline foam & ocean.
                    if has_coast && wx > 0.0 {
                        let (csr, csg, csb) = if wx < 1.38 {
                            (foam_r, foam_g, foam_b)
                        } else {
                            let rip = fast_sin(wx * 1.9 + ocean_phase);
                            let sun_dx = (x as f32 - c.sun_x) + rip * rip_amp;
                            let sun_spec = 1.0 / (1.0 + sun_dx * sun_dx * sun_spec_k);
                            let sparkle = if rip > 0.35 { (rip - 0.35) * 1.4 } else { 0.0 };
                            let rip_norm = rip * 0.5 + 0.5;

                            (
                                10.0 + sun_spec * (165.0 + sparkle * 65.0),
                                22.0 + sun_spec * (85.0 + sparkle * 50.0) + rip_norm * 8.0,
                                54.0 + sun_spec * 45.0 + rip_norm * 18.0,
                            )
                        };
                        lr = lerp_f(lr, csr, c.weights.coast);
                        lg = lerp_f(lg, csg, c.weights.coast);
                        lb = lerp_f(lb, csb, c.weights.coast);
                    }
                    (lr, lg, lb)
                };

                let (br, bg, bb) = if blend_cyber {
                    let cx = floor_i(wx);
                    let fx = wx - cx as f32;
                    let x_line = fx < 0.075 || fx > 0.925;
                    let checker = ((cx + cz) & 1) != 0;

                    let mut cr = if checker { 3.0 } else { 1.0 };
                    let mut cg = if checker { 18.0 } else { 11.0 };
                    let mut cb = if checker { 46.0 } else { 30.0 };
                    if x_line || z_line {
                        cr += cyb_r;
                        cg += cyb_g;
                        cb += cyb_b;
                    }
                    (
                        lerp_f(cr, sr, c.world_vis) as i32 + hg_add_r,
                        lerp_f(cg, sg, c.world_vis) as i32 + hg_add_g,
                        lerp_f(cb, sb, c.world_vis) as i32 + hg_add_b,
                    )
                } else {
                    (
                        sr as i32 + hg_add_r,
                        sg as i32 + hg_add_g,
                        sb as i32 + hg_add_b,
                    )
                };

                let d = match x & 3 {
                    0 => bh0,
                    1 => bh1,
                    2 => bh2,
                    _ => bh3,
                };
                *px = Abgr::from_scanned_rgb(br + d, bg + d, bb + d, scan).0;
                wx += wx_step;
            }
        }
    }
}
