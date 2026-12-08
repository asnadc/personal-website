//! Dynamic entities: upper-sky bird flock with articulated wings and spatial lighting.
//! Alpine snow and third-person hover-glider will be added in Step 4.

use crate::fb::Framebuffer;
use crate::math::{clamp_f, fast_sin, hash_f, lerp_f, round_i, smoothstep, wrap_f};
use crate::scene::{FrameCtx, NUM_BIRDS};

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
