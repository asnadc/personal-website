//! Dynamic entities: upper-sky bird flock with articulated wings, gentle
//! drifting Alpine snow, and third-person flying hover-glider.

use crate::fb::{BASE_GROUND_H, Framebuffer};
use crate::math::{clamp_f, fast_sin, hash_f, lerp_f, round_i, smoothstep, wrap_f};
use crate::scene::{FrameCtx, NUM_BIRDS, NUM_SNOW};

struct NearBirdParams {
    fx1: f32,
    fx2: f32,
    ax1: f32,
    ax2: f32,
    ph: f32,
}

struct BirdProfile {
    flap: f32,
    glide: f32,
    near: Option<NearBirdParams>,
}

/// Foreground dynamic flock (5 birds) with incommensurate weaves plus 2 distant
/// high-altitude birds.
const BIRDS: [BirdProfile; NUM_BIRDS] = [
    BirdProfile {
        flap: 4.0,
        glide: 0.56,
        near: Some(NearBirdParams {
            fx1: 0.17,
            fx2: 0.31,
            ax1: 28.0,
            ax2: 14.0,
            ph: 0.4,
        }),
    },
    BirdProfile {
        flap: 4.6,
        glide: 0.72,
        near: Some(NearBirdParams {
            fx1: 0.21,
            fx2: 0.27,
            ax1: 34.0,
            ax2: 12.0,
            ph: 2.1,
        }),
    },
    BirdProfile {
        flap: 5.0,
        glide: 0.64,
        near: Some(NearBirdParams {
            fx1: 0.14,
            fx2: 0.35,
            ax1: 30.0,
            ax2: 16.0,
            ph: 4.3,
        }),
    },
    BirdProfile {
        flap: 4.3,
        glide: 0.81,
        near: Some(NearBirdParams {
            fx1: 0.24,
            fx2: 0.19,
            ax1: 36.0,
            ax2: 11.0,
            ph: 1.2,
        }),
    },
    BirdProfile {
        flap: 5.3,
        glide: 0.69,
        near: Some(NearBirdParams {
            fx1: 0.19,
            fx2: 0.29,
            ax1: 32.0,
            ax2: 15.0,
            ph: 5.1,
        }),
    },
    BirdProfile {
        flap: 5.8,
        glide: 0.85,
        near: None,
    },
    BirdProfile {
        flap: 6.4,
        glide: 0.61,
        near: None,
    },
];

/// Layer 7: organic splitting/merging bird flock with lighting-aware underside.
pub fn draw_birds(c: &FrameCtx, fb: &mut Framebuffer) {
    let birds_vis = c.birds_vis * (1.0 - c.weights.alpine * 0.85);
    if birds_vis <= 0.01 {
        return;
    }

    // Scene-blended backlit silhouette and horizon-lit underside base colors.
    let base_body_r = c.scene_mix(10.0, 26.0, 12.0);
    let base_body_g = c.scene_mix(26.0, 14.0, 30.0);
    let base_body_b = c.scene_mix(48.0, 34.0, 52.0);

    let base_rim_r = c.scene_mix(74.0, 250.0, 96.0);
    let base_rim_g = c.scene_mix(202.0, 170.0, 234.0);
    let base_rim_b = c.scene_mix(244.0, 96.0, 216.0);

    let wrap_main = (c.w + 160) as f32;
    let flock_x = wrap_f(48.0 + c.t * 14.0 - c.curve_drift * 10.0, wrap_main) - 80.0;
    let flock_y = 32.0 * c.sky_scale + fast_sin(c.t * 0.28) * 6.0 * c.sky_scale;

    let wrap_far = (c.w + 110) as f32;
    let sun_inv_w2 = 1.0 / ((58.0 * c.w_scale) * (58.0 * c.w_scale) + 1.0);

    for (i, bird) in BIRDS.iter().enumerate() {
        let id = (i as u32 + 17) * 5;
        let phase = hash_f(id + 3) * core::f32::consts::TAU;
        let near_bird = bird.near.is_some();

        let (bx, by, span, alpha, effort) = if let Some(nb) = &bird.near {
            let t1 = c.t * nb.fx1 + nb.ph;
            let t2 = c.t * nb.fx2 + nb.ph * 1.7;
            let rel_x = fast_sin(t1) * nb.ax1 + fast_sin(t2) * nb.ax2;
            let rel_y = fast_sin(c.t * (0.31 + i as f32 * 0.07) + phase) * 9.5
                + fast_sin(c.t * 0.68 + nb.ph) * 3.5;

            let bx = wrap_f(flock_x + rel_x + 80.0, wrap_main) - 80.0;
            let by = flock_y + rel_y * c.sky_scale;
            let span = if i == 0 {
                5
            } else if i <= 2 {
                4
            } else {
                3
            };
            let base_a = if i == 0 {
                0.90
            } else if span >= 4 {
                0.82
            } else {
                0.72
            };
            // Derivative proxy: cos(x) = sin(x + pi/2); positive when surging forward.
            let effort = fast_sin(t1 + core::f32::consts::FRAC_PI_2) * 0.65;
            (bx, by, span, base_a * birds_vis, effort)
        } else {
            // Distant high-altitude birds (2 slots): independent counter-drift & loose pair.
            let fi = i - 5;
            let speed = if fi == 0 { -5.8 } else { 7.4 };
            let start_x = hash_f(id + 1) * wrap_far;
            let base_y = (14.0 + hash_f(id + 2) * 20.0) * c.sky_scale;
            let bx = wrap_f(start_x + c.t * speed - c.curve_drift * 4.0, wrap_far) - 55.0;
            let by = base_y + fast_sin(c.t * 0.55 + phase) * 3.0 * c.sky_scale;
            let span = if fi == 0 { 2 } else { 3 };
            let base_a = if fi == 0 { 0.48 } else { 0.58 };
            (bx, by, span, base_a * birds_vis, 0.0)
        };

        // Flap-and-glide envelope biased by forward surge effort.
        let glide_env = fast_sin(c.t * bird.glide + phase * 1.3) + effort * 0.45;
        let flap_amp = 0.22 + 0.78 * smoothstep(-0.15, 0.45, glide_env);

        // Articulated wing: outer wingtip lags slightly behind the inner forearm.
        let beat_in = fast_sin(c.t * bird.flap + phase) * flap_amp;
        let beat_out = fast_sin(c.t * bird.flap + phase - 0.65) * flap_amp;

        let cx = round_i(bx);
        let cy = round_i(by - beat_in * if near_bird { 0.65 } else { 0.35 });
        if cx < -8 || cx >= c.w + 8 || cy < 2 || cy >= c.horizon - 3 {
            continue;
        }

        // Spatial lighting modulation: horizon glow height + Sunset sun proximity.
        let horiz_k = clamp_f(cy as f32 / c.horizon as f32, 0.0, 1.0);
        let sun_prox = if c.weights.coast > 0.01 {
            let sdx = bx - c.sun_x;
            (1.0 / (1.0 + sdx * sdx * sun_inv_w2)) * c.weights.coast
        } else {
            0.0
        };

        // Darken silhouette slightly when backlit near the sun; brighten underside bounce.
        let sil_k = 1.0 - sun_prox * 0.32;
        let body_r = (base_body_r * sil_k) as i32;
        let body_g = (base_body_g * sil_k) as i32;
        let body_b = (base_body_b * sil_k) as i32;

        let rim_r = lerp_f(base_rim_r, 255.0, sun_prox * 0.75) as i32;
        let rim_g = lerp_f(base_rim_g, 224.0, sun_prox * 0.75) as i32;
        let rim_b = lerp_f(base_rim_b, 148.0, sun_prox * 0.75) as i32;

        // Underside highlight reacts to horizon proximity, sun glow, and wing lift.
        let wing_open = 0.74 + 0.26 * clamp_f(0.5 - 0.5 * beat_in, 0.0, 1.0);
        let light_k = ((0.48 + 0.52 * horiz_k + sun_prox * 0.42) * wing_open).min(1.25);

        // Compact bird body core + soft lit underbelly on larger birds.
        fb.blend_alpha(cx, cy, body_r, body_g, body_b, alpha);
        if span >= 4 {
            fb.blend_alpha(cx + 1, cy, body_r, body_g, body_b, alpha);
            let belly_a = 0.28 * light_k * alpha;
            fb.blend_alpha(cx, cy + 1, rim_r, rim_g, rim_b, belly_a);
            fb.blend_alpha(cx + 1, cy + 1, rim_r, rim_g, rim_b, belly_a * 0.85);
        } else if near_bird || sun_prox > 0.35 {
            fb.blend_alpha(cx, cy + 1, rim_r, rim_g, rim_b, 0.22 * light_k * alpha);
        }

        let mut prev_wy = 0;
        for w in 1..=span {
            let wf = w as f32 / span as f32;
            // Natural M-arch resting profile + elastic forearm/wingtip beat.
            let arch = -1.35 * (4.0 * wf * (1.0 - wf)) + 0.30 * wf * wf;
            let inner_k = wf * (1.0 - 0.40 * wf);
            let outer_k = wf * wf;
            let wy_f =
                arch + (beat_in * inner_k * 0.55 + beat_out * outer_k * 0.75) * span as f32 * 0.52;
            let wy = round_i(wy_f);
            if cy + wy >= c.horizon - 2 {
                continue;
            }

            let lx = cx - w;
            let rx = if span >= 4 { cx + 1 + w } else { cx + w };

            // Bridge vertical step > 1px so fast wingbeats never break into dots.
            if (wy - prev_wy).abs() > 1 {
                let mid_y = cy + (prev_wy + wy) / 2;
                fb.blend_alpha(lx, mid_y, body_r, body_g, body_b, alpha * 0.62);
                fb.blend_alpha(rx, mid_y, body_r, body_g, body_b, alpha * 0.62);
            }
            prev_wy = wy;

            let tip_a = if w == span { alpha * 0.85 } else { alpha };
            fb.blend_alpha(lx, cy + wy, body_r, body_g, body_b, tip_a);
            fb.blend_alpha(rx, cy + wy, body_r, body_g, body_b, tip_a);

            // Contiguous horizon/sun-lit underwing highlight (root -> mid-wing, no gap).
            if w <= 2 && (span >= 4 || (w == 1 && (near_bird || sun_prox > 0.25))) {
                let ra = (if w == 1 { 0.38 } else { 0.24 }) * light_k * alpha;
                fb.blend_alpha(lx, cy + wy + 1, rim_r, rim_g, rim_b, ra);
                fb.blend_alpha(rx, cy + wy + 1, rim_r, rim_g, rim_b, ra);
            }
        }
    }
}

/// Layer 10: gentle drifting snow particles active in the Aurora Alpine scene.
pub fn draw_snow(c: &FrameCtx, fb: &mut Framebuffer) {
    if c.weights.alpine <= 0.01 {
        return;
    }

    for i in 0..NUM_SNOW {
        let id = (i as u32 + 53) * 7;
        let x0 = hash_f(id) * c.w as f32;
        let y0 = hash_f(id + 1) * c.h as f32;
        let spd = 18.0 + hash_f(id + 2) * 26.0;
        let drift = fast_sin(c.t * 1.2 + hash_f(id + 3) * core::f32::consts::TAU) * 14.0;

        let sx = wrap_f(x0 + drift - c.journey_t * 12.0, c.w as f32) as i32;
        let sy = wrap_f(y0 + c.t * spd, c.h as f32) as i32;

        let a = (0.40 + 0.35 * hash_f(id + 4)) * c.weights.alpine;
        fb.blend_alpha(sx, sy, 210, 240, 255, a);
    }
}

/// Layer 11: retro-futuristic flying hover-glider (rear 3rd-person view).
pub fn draw_vehicle(c: &FrameCtx, fb: &mut Framebuffer) {
    let enter = c.ship_enter;
    if enter <= 0.001 {
        return;
    }

    let thr = c.throttle;
    let boost = thr.max(0.0);
    let brake = (-thr).max(0.0);

    // Constant-frequency hover bob (no phase-sweep jitter during throttle ramps).
    let bob = fast_sin(c.t * 2.5) * (2.2 - boost * 0.45);
    let steer_scale = lerp_f(0.75, 1.0, c.w_scale);
    let raw_dx =
        (c.curve * 15.0 + fast_sin(c.t * 0.85) * 5.0) * c.w_scale + c.steer * 24.0 * steer_scale;
    let max_dx = ((c.w / 2) as f32 - 22.0).max(8.0);

    let ship_target_y = c.horizon as f32 + c.ground_h * (44.0 / BASE_GROUND_H) - thr * 4.5;
    let cx_f = (c.w / 2) as f32 + clamp_f(raw_dx, -max_dx, max_dx);
    let cy_f = lerp_f((c.h + 24) as f32, ship_target_y, enter) + bob;

    let cx = round_i(cx_f);
    let cy = round_i(cy_f);
    let bank = c.curve * 0.24 + c.steer * 0.16;

    // Soft ground shadow underneath the craft.
    let shadow_y = round_i(lerp_f((c.h + 28) as f32, ship_target_y + 19.0, enter));
    let shadow_w = (17.0 - bob * 0.5 - thr * 1.5) as i32;
    for dy in -2_i32..=2 {
        let row_w = shadow_w - dy.abs() * 4;
        for dx in -row_w..=row_w {
            fb.blend_alpha(cx + dx, shadow_y + dy, 0, 4, 14, 0.36 * enter);
        }
    }

    // Soft aerodynamic wingtip contrails curving with flight path and speed.
    let trail_len = 15 + (boost * 7.0 - brake * 5.0) as i32;
    let trail_base = (0.34 + boost * 0.16 - brake * 0.14) * enter;
    let trail_step_y = 0.85 + boost * 0.15;
    for side in [-1_i32, 1] {
        let tip_x = cx_f + (side * 19) as f32;
        let tip_y = cy_f + 4.5 + (side * 19) as f32 * bank;

        for s in 1..=trail_len {
            let u = s as f32 / trail_len as f32;
            let fade = (1.0 - u) * (1.0 - u) * trail_base;
            let px =
                (tip_x - (c.curve + c.steer * 0.6) * u * u * 7.5 + side as f32 * u * 2.5) as i32;
            let py = (tip_y + s as f32 * trail_step_y) as i32;
            fb.blend_alpha(px, py, 160, 232, 255, fade);
            if s < trail_len / 2 {
                fb.blend_alpha(px - side, py, 120, 210, 250, fade * 0.55);
            }
        }
    }

    // Swept delta wings with gentle banking tilt and subtle braking trim.
    for dx in -20_i32..=20 {
        let adx = dx.abs();
        let tilt_y = (dx as f32 * bank) as i32;
        let wy_top = cy - 1 + (adx / 5) + tilt_y;
        let wy_bot = cy + 3 + (adx / 8) + tilt_y;

        for y in wy_top..=wy_bot {
            let (r, g, b) = if adx >= 17 {
                (40, 225, 255)
            } else if y == wy_top {
                (120, 215, 250)
            } else if y == wy_bot {
                if brake > 0.05 && (6..=15).contains(&adx) {
                    (
                        12 + (195.0 * brake) as i32,
                        26 + (72.0 * brake) as i32,
                        52 + (32.0 * brake) as i32,
                    )
                } else {
                    (12, 26, 52)
                }
            } else {
                (24, 52, 88)
            };
            fb.put_px(cx + dx, y, r, g, b);
        }
    }

    // Central fuselage body.
    for dy in -5_i32..=4 {
        let hw = (if dy < 0 { 6 + dy } else { 7 - dy / 2 }).max(2);
        for dx in -hw..=hw {
            let adx = dx.abs();
            let (r, g, b) = if adx <= 1 && dy <= 0 {
                (170, 235, 255)
            } else if dy >= 3 {
                (18, 34, 64)
            } else {
                (46, 88, 132)
            };
            fb.put_px(cx + dx, cy + dy, r, g, b);
        }
    }

    // Glossy cockpit canopy.
    for dy in -4_i32..=-1 {
        let hw = if dy == -4 { 2 } else { 3 };
        for dx in -hw..=hw {
            let (r, g, b) = if dx == -1 && dy <= -2 {
                (110, 230, 255)
            } else {
                (10, 32, 66)
            };
            fb.put_px(cx + dx, cy + dy, r, g, b);
        }
    }

    // Twin rear ion thrusters with steady pulse, boost afterburner plumes, and brake dimming.
    let pulse = (0.88 + 0.12 * fast_sin(c.t * 7.5))
        * (1.0 + c.steer.abs() * 0.12)
        * (1.0 + boost * 0.55 - brake * 0.45);
    let plume_len = if boost > 0.02 {
        3 + (boost * 11.0) as i32
    } else {
        0
    };
    let glow_y1 = 3 + (boost * 3.0) as i32;

    for side in [-1_i32, 1] {
        let tx = cx + side * 4;
        let ty = cy + 3 + ((side * 4) as f32 * bank) as i32;

        let core_r = lerp_f(200.0, 255.0, boost) as i32 - (65.0 * brake) as i32;
        let core_g = lerp_f(248.0, 255.0, boost) as i32 - (45.0 * brake) as i32;
        let core_b = 255 - (30.0 * brake) as i32;
        fb.put_px(tx, ty, core_r, core_g, core_b);
        fb.put_px(
            tx + side,
            ty,
            90 + (95.0 * boost) as i32 - (35.0 * brake) as i32,
            220 + (35.0 * boost) as i32 - (40.0 * brake) as i32,
            255 - (25.0 * brake) as i32,
        );

        // Tapered afterburner ion plume trailing beneath each nozzle during boost.
        if plume_len > 0 {
            let sway_k = (c.curve + c.steer * 0.6) * 3.2;
            for py_off in 1..=plume_len {
                let u = py_off as f32 / (plume_len + 1) as f32;
                let k = (1.0 - u)
                    * (1.0 - u)
                    * boost
                    * enter
                    * (0.90 + 0.10 * fast_sin(c.t * 12.0 + (py_off + side) as f32));
                let px = tx - (sway_k * u * u) as i32;
                let py = ty + py_off;

                fb.blend_add(
                    px,
                    py,
                    (165.0 * k) as i32,
                    (235.0 * k) as i32,
                    (255.0 * k) as i32,
                );
                if u < 0.65 {
                    let edge_k = k * 0.55;
                    let er = (45.0 * edge_k) as i32;
                    let eg = (175.0 * edge_k) as i32;
                    let eb = (245.0 * edge_k) as i32;
                    fb.blend_add(px - 1, py, er, eg, eb);
                    fb.blend_add(px + 1, py, er, eg, eb);
                }
            }
        }

        for gy in -2..=glow_y1 {
            for gx in -2_i32..=2 {
                let d2 = (gx * gx + gy * gy) as f32;
                let glow = (1.0 / (1.0 + d2 * 0.75)) * pulse * enter;
                fb.blend_add(
                    tx + gx,
                    ty + gy,
                    ((35.0 + 55.0 * boost) * glow) as i32,
                    ((145.0 + 45.0 * boost) * glow) as i32,
                    (205.0 * glow) as i32,
                );
            }
        }
    }
}
