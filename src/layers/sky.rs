//! Sky rendering layers: gradient + Amiga copperbars, 3D starfield + shooting
//! stars, alpine aurora curtains, sunset coast disk, and stratified parallax clouds.

use crate::color::{Abgr, Rgb, bayer_row, scan_factor};
use crate::fb::Framebuffer;
use crate::math::{clamp_f, fast_sin, floor_i, hash_f, hash_u32, lerp_f, smoothstep, wrap_f};
use crate::scene::{FrameCtx, NUM_CLOUDS, NUM_STARS};

/// Layer 1: biome-blended sky gradient, horizon glow, 4 Amiga copperbars,
/// and 4x4 Bayer ordered dithering.
pub fn draw_sky(c: &FrameCtx, fb: &mut Framebuffer) {
    let sy = c.sky_scale;
    let bars: [(f32, [u8; 3]); 4] = [
        ((34.0 + fast_sin(c.t * 0.95) * 20.0) * sy, [10, 75, 220]),
        (
            (46.0 + fast_sin(c.t * 0.95 + 0.9) * 22.0) * sy,
            [0, 175, 255],
        ),
        (
            (58.0 + fast_sin(c.t * 0.95 + 1.8) * 20.0) * sy,
            [90, 235, 255],
        ),
        (
            (70.0 + fast_sin(c.t * 0.65 + 2.7) * 16.0) * sy,
            [35, 95, 200],
        ),
    ];
    let half_h = 10.5 * sy;

    let copper_strength = lerp_f(1.0, c.scene_mix(0.34, 0.12, 0.08), c.world_vis);
    let hg_r = lerp_f(42.0, c.scene_mix(54.0, 165.0, 48.0), c.world_vis);
    let hg_g = lerp_f(175.0, c.scene_mix(175.0, 88.0, 165.0), c.world_vis);
    let hg_b = lerp_f(215.0, c.scene_mix(195.0, 76.0, 210.0), c.world_vis);
    let hg_band = ((18.0 * sy) as i32).max(18);

    for y in 0..=c.horizon {
        let ny = y as f32 / c.horizon as f32;
        let ny2 = ny * ny;

        let sky_r = c.scene_mix(4.0 + ny2 * 26.0, 14.0 + ny2 * 96.0, 2.0 + ny2 * 14.0);
        let sky_g = c.scene_mix(14.0 + ny2 * 88.0, 12.0 + ny2 * 48.0, 10.0 + ny2 * 52.0);
        let sky_b = c.scene_mix(34.0 + ny * 108.0, 46.0 + ny * 68.0, 28.0 + ny * 86.0);

        let mut sr = lerp_f(2.0 + ny2 * 10.0, sky_r, c.world_vis) as i32;
        let mut sg = lerp_f(8.0 + ny2 * 52.0, sky_g, c.world_vis) as i32;
        let mut sb = lerp_f(24.0 + ny * 96.0, sky_b, c.world_vis) as i32;

        let dist_h = c.horizon - y;
        if dist_h < hg_band {
            let hg = 1.0 - dist_h as f32 / hg_band as f32;
            let hg = hg * hg * hg;
            sr += (hg * hg_r) as i32;
            sg += (hg * hg_g) as i32;
            sb += (hg * hg_b) as i32;
        }

        if copper_strength > 0.02 {
            for &(bar_y, [br, bg, bb]) in &bars {
                let dy = (y as f32 - bar_y).abs();
                if dy < half_h {
                    let k = 1.0 - (dy / half_h);
                    let body = k * k * copper_strength;
                    let spec = body * k * k;
                    sr += (f32::from(br) * body + 95.0 * spec) as i32;
                    sg += (f32::from(bg) * body + 120.0 * spec) as i32;
                    sb += (f32::from(bb) * body + 130.0 * spec) as i32;
                }
            }
        }

        let scan = scan_factor(y);
        let [d0, d1, d2, d3] = bayer_row(y);
        let tile = [
            Abgr::from_scanned_rgb(
                sr + i32::from(d0),
                sg + i32::from(d0),
                sb + i32::from(d0),
                scan,
            )
            .0,
            Abgr::from_scanned_rgb(
                sr + i32::from(d1),
                sg + i32::from(d1),
                sb + i32::from(d1),
                scan,
            )
            .0,
            Abgr::from_scanned_rgb(
                sr + i32::from(d2),
                sg + i32::from(d2),
                sb + i32::from(d2),
                scan,
            )
            .0,
            Abgr::from_scanned_rgb(
                sr + i32::from(d3),
                sg + i32::from(d3),
                sb + i32::from(d3),
                scan,
            )
            .0,
        ];

        if let Some(row) = fb.row_mut(y) {
            let (chunks, rem) = row.as_chunks_mut::<4>();
            chunks.fill(tile);
            for (dst, &src) in rem.iter_mut().zip(tile.iter()) {
                *dst = src;
            }
        }
    }
}

fn draw_shooting_stars(c: &FrameCtx, fb: &mut Framebuffer, vis: f32) {
    if vis <= 0.05 {
        return;
    }

    const PERIOD: f32 = 7.5;
    let idx = floor_i(c.t / PERIOD);
    let local_t = c.t - idx as f32 * PERIOD;
    if local_t > 0.85 {
        return;
    }

    let u = local_t / 0.85;
    let fade = fast_sin(u * core::f32::consts::PI) * vis;
    if fade <= 0.01 {
        return;
    }

    let seed = ((idx + 11) as u32).wrapping_mul(19);
    let x0 = (50.0 + hash_f(seed) * 210.0) * c.w_scale;
    let y0 = (10.0 + hash_f(seed + 1) * 26.0) * c.sky_scale;
    let dir = if (hash_u32(seed + 2) & 1) != 0 {
        1.0
    } else {
        -1.0
    };

    let head_x = x0 + dir * u * 54.0 * c.w_scale;
    let head_y = y0 + u * 22.0 * c.sky_scale;

    for s in 0..14 {
        let sf = 1.0 - s as f32 / 14.0;
        let px = (head_x - dir * s as f32 * 1.4) as i32;
        let py = (head_y - s as f32 * 0.57) as i32;
        if py >= c.horizon - 8 {
            continue;
        }

        let k = sf * sf * fade;
        fb.blend_add(
            px,
            py,
            (160.0 * k) as i32,
            (225.0 * k) as i32,
            (255.0 * k) as i32,
        );
    }
}

/// Layer 2: 3D perspective starfield with boost-reactive streaks + periodic shooting stars.
pub fn draw_stars(c: &FrameCtx, fb: &mut Framebuffer) {
    let star_vis = lerp_f(1.0, c.scene_mix(0.55, 0.18, 0.85), c.world_vis);
    let cx = (c.w / 2) as f32;
    let cy = c.horizon as f32 - 16.0 * c.sky_scale;
    let sx_k = 95.0 * c.w_scale;
    let sy_k = 65.0 * c.sky_scale;
    let boost = c.throttle.max(0.0);
    let streak_step = 0.016 * (1.0 + boost * 0.85);
    let streak_n = if boost > 0.25 { 4 } else { 3 };

    for i in 0..NUM_STARS {
        let id = (i as u32 + 1) * 3;
        let sx0 = (hash_f(id) - 0.5) * 2.4;
        let sy0 = (hash_f(id + 1) - 0.5) * 1.4;
        let z0 = hash_f(id + 2);

        let speed = 0.20 + (i & 3) as f32 * 0.05;
        let mut pz = z0 - c.journey_t * speed;
        pz -= floor_i(pz) as f32;
        pz += 0.03;

        let bright = 1.03 - pz;
        let bright = bright * bright * star_vis;

        for s in 0..streak_n {
            let tz = pz + s as f32 * streak_step;
            let px = (cx + (sx0 / tz) * sx_k) as i32;
            let py = (cy + (sy0 / tz) * sy_k) as i32;
            if py >= c.horizon {
                continue;
            }

            let fade = match s {
                0 => 1.0,
                1 => 0.48,
                2 => 0.22,
                _ => 0.12 * boost,
            };
            fb.blend_add(
                px,
                py,
                (150.0 * bright * fade) as i32,
                (215.0 * bright * fade) as i32,
                (245.0 * bright * fade) as i32,
            );
        }
    }

    draw_shooting_stars(
        c,
        fb,
        (c.weights.valley * 0.75 + c.weights.alpine) * c.world_vis,
    );
}

/// Layer 3: undulating dual-curtain aurora borealis active in the Alpine biome.
pub fn draw_aurora(c: &FrameCtx, fb: &mut Framebuffer) {
    if c.weights.alpine <= 0.01 {
        return;
    }

    let sy = c.sky_scale;
    let band1_lo = 14.0 * sy;
    let band1_hi = 26.0 * sy;
    let band2_lo = 10.0 * sy;
    let band2_hi = 22.0 * sy;
    let inv_b1_lo = 1.0 / band1_lo;
    let inv_b1_hi = 1.0 / band1_hi;
    let inv_b2_lo = 1.0 / band2_lo;
    let inv_b2_hi = 1.0 / band2_hi;
    let alp_b2 = 55.0 * c.weights.alpine;
    let y_limit = c.horizon - 12;
    if y_limit <= 6 {
        return;
    }

    for x in 0..c.w {
        let fx = x as f32 * 0.025;
        let wave1 =
            (fast_sin(fx * 1.4 + c.t * 0.38) * 14.0 + fast_sin(fx * 3.1 - c.t * 0.24) * 6.0) * sy;
        let wave2 = fast_sin(fx * 1.9 - c.t * 0.31 + 2.0) * 11.0 * sy;

        let base_y1 = 30.0 * sy + wave1;
        let base_y2 = 46.0 * sy + wave2;
        let shimmer_alp = (0.65 + 0.35 * fast_sin(fx * 4.5 + c.t * 0.7)) * c.weights.alpine;

        let y_min = floor_i((base_y1 - band1_lo).min(base_y2 - band2_lo)).max(6);
        let y_max = (floor_i((base_y1 + band1_hi).max(base_y2 + band2_hi)) + 1).min(y_limit);
        if y_min >= y_max {
            continue;
        }

        fb.for_each_col_px(x, y_min, y_max - 1, |y, px| {
            let d1 = y as f32 - base_y1;
            let d2 = y as f32 - base_y2;

            let a1 = if d1 > -band1_lo && d1 < band1_hi {
                1.0 - if d1 < 0.0 {
                    -d1 * inv_b1_lo
                } else {
                    d1 * inv_b1_hi
                }
            } else {
                0.0
            };
            let a2 = if d2 > -band2_lo && d2 < band2_hi {
                1.0 - if d2 < 0.0 {
                    -d2 * inv_b2_lo
                } else {
                    d2 * inv_b2_hi
                }
            } else {
                0.0
            };

            let intensity = (a1 * a1 * 0.75 + a2 * a2 * 0.55) * shimmer_alp;
            if intensity <= 0.02 {
                return;
            }

            *px = Abgr(*px)
                .blend_add(
                    (18.0 * intensity) as i32,
                    (155.0 * intensity) as i32,
                    (135.0 * intensity + a2 * alp_b2) as i32,
                )
                .0;
        });
    }
}

/// Layer 4: sunset coast solar disk with horizon glare, 3-stop gradient,
/// animated retro scan-slices, anti-aliased rim, and radial halo.
pub fn draw_sunset_sun(c: &FrameCtx, fb: &mut Framebuffer) {
    if c.weights.coast <= 0.01 {
        return;
    }

    let sun_x = c.sun_x as i32;
    let rad = ((24.0 * lerp_f(0.82, 1.0, c.w_scale)) as i32).max(10);
    let sun_y = c.horizon - (rad * 10) / 24;

    let r_f = rad as f32;
    let r2 = r_f * r_f;
    let inv_2r = 1.0 / (2.0 * r_f);
    let halo_rad = rad + 16;
    let halo_span = (halo_rad * halo_rad) as f32 - r2;

    // Wide low-sun atmospheric glare along the horizon.
    let glare_w = rad * 3;
    let glare_h = ((12.0 * c.sky_scale) as i32).max(8);
    for gy in 0..glare_h {
        let y = c.horizon - gy;
        if y < 0 {
            break;
        }
        let vy = 1.0 - gy as f32 / glare_h as f32;
        let vy = vy * vy;
        for dx in -glare_w..=glare_w {
            let x = sun_x + dx;
            if x < 0 || x >= c.w {
                continue;
            }
            let vx = 1.0 - dx.abs() as f32 / glare_w as f32;
            let g = vx * vx * vy * 0.28 * c.weights.coast;
            if g > 0.005 {
                fb.blend_add(
                    x,
                    y,
                    (210.0 * g) as i32,
                    (85.0 * g) as i32,
                    (65.0 * g) as i32,
                );
            }
        }
    }

    let y_min = (sun_y - halo_rad).max(0);
    let x_min = (sun_x - halo_rad).max(0);
    let x_max = (sun_x + halo_rad).min(c.w - 1);
    let disk_r2 = (rad + 1) * (rad + 1);
    let halo_r2 = halo_rad * halo_rad;

    for y in y_min..=c.horizon {
        let dy = y - sun_y;
        let dy2 = dy * dy;

        // 3-stop solar gradient: incandescent cream -> vivid amber -> deep coral-magenta.
        let ny = clamp_f((y - (sun_y - rad)) as f32 / (rad * 2) as f32, 0.0, 1.0);
        let (sr_f, sg_f, sb_f) = if ny < 0.5 {
            let u = ny * 2.0;
            (255.0, lerp_f(246.0, 162.0, u), lerp_f(188.0, 68.0, u))
        } else {
            let u = (ny - 0.5) * 2.0;
            (
                lerp_f(255.0, 226.0, u),
                lerp_f(162.0, 52.0, u),
                lerp_f(68.0, 98.0, u),
            )
        };

        // Subtle retro horizontal scan-slices in the lower half of the disk.
        let mut slice_alpha = 1.0;
        if ny > 0.48 {
            let low = (ny - 0.48) / 0.52;
            let phase = wrap_f(low * 5.0 - c.t * 0.18, 1.0);
            let gap = 0.08 + low * 0.22;
            if phase < gap {
                let edge_s =
                    smoothstep(0.0, 0.04, phase) * (1.0 - smoothstep(gap - 0.04, gap, phase));
                slice_alpha = 1.0 - edge_s * (0.55 + low * 0.30);
            }
        }

        let sr = sr_f as i32;
        let sg = sg_f as i32;
        let sb = sb_f as i32;

        for x in x_min..=x_max {
            let dx = x - sun_x;
            let d2 = dx * dx + dy2;

            if d2 <= disk_r2 {
                let aa = clamp_f((r2 - d2 as f32) * inv_2r + 0.5, 0.0, 1.0);
                if aa > 0.0 {
                    fb.blend_alpha(x, y, sr, sg, sb, 0.96 * aa * slice_alpha * c.weights.coast);
                }
                if aa < 1.0 {
                    let rim = (1.0 - aa) * 0.45 * c.weights.coast;
                    fb.blend_add(
                        x,
                        y,
                        (220.0 * rim) as i32,
                        (115.0 * rim) as i32,
                        (70.0 * rim) as i32,
                    );
                }
            } else if d2 <= halo_r2 {
                let h = 1.0 - (d2 as f32 - r2) / halo_span;
                let h2 = h * h;
                let halo = (h2 * h * 0.42 + h2 * 0.12) * c.weights.coast;
                fb.blend_add(
                    x,
                    y,
                    (225.0 * halo) as i32,
                    (105.0 * halo) as i32,
                    (68.0 * halo) as i32,
                );
            }
        }
    }
}

#[derive(Copy, Clone)]
struct CloudPalette {
    top: Rgb,
    bottom: Rgb,
}

#[derive(Copy, Clone)]
struct CloudPuff {
    cx: i32,
    cy: i32,
    rx: i32,
    ry: i32,
}

fn draw_cloud_puff(
    c: &FrameCtx,
    fb: &mut Framebuffer,
    puff: CloudPuff,
    pal: CloudPalette,
    alpha: f32,
) {
    if puff.cx + puff.rx < 0
        || puff.cx - puff.rx >= c.w
        || puff.cy + puff.ry < 0
        || puff.cy - puff.ry >= c.horizon
    {
        return;
    }

    let inv_rx2 = 1.0 / (puff.rx * puff.rx) as f32;
    let inv_ry2 = 1.0 / (puff.ry * puff.ry) as f32;

    let mut dy_min = -puff.ry;
    let mut dy_max = puff.ry;
    if puff.cy + dy_min < 0 {
        dy_min = -puff.cy;
    }
    if puff.cy + dy_max >= c.horizon - 2 {
        dy_max = c.horizon - 3 - puff.cy;
    }

    let mut dx_min = -puff.rx;
    let mut dx_max = puff.rx;
    if puff.cx + dx_min < 0 {
        dx_min = -puff.cx;
    }
    if puff.cx + dx_max >= c.w {
        dx_max = c.w - 1 - puff.cx;
    }

    for dy in dy_min..=dy_max {
        let y = puff.cy + dy;
        let ny = (dy + puff.ry) as f32 / (puff.ry * 2 + 1) as f32;
        let ny2 = ny * ny;
        let dy2 = (dy * dy) as f32 * inv_ry2;

        // Vertical gradient: shadowed upper body -> horizon-lit underside.
        let cr = lerp_f(pal.top.r as f32, pal.bottom.r as f32, ny2) as i32;
        let cg = lerp_f(pal.top.g as f32, pal.bottom.g as f32, ny2) as i32;
        let cb = lerp_f(pal.top.b as f32, pal.bottom.b as f32, ny2) as i32;

        for dx in dx_min..=dx_max {
            let d2 = (dx * dx) as f32 * inv_rx2 + dy2;
            if d2 >= 1.0 {
                continue;
            }

            let a = alpha * clamp_f((1.0 - d2) * 1.65, 0.0, 1.0);
            fb.blend_alpha(puff.cx + dx, y, cr, cg, cb, a);
        }
    }
}

/// Layer 5: stratified two-plane parallax clouds (3 overlapping puffs per bank).
pub fn draw_clouds(c: &FrameCtx, fb: &mut Framebuffer) {
    if c.world_vis <= 0.01 {
        return;
    }

    let pal = CloudPalette {
        top: Rgb::new(
            c.scene_mix(14.0, 58.0, 22.0) as i32,
            c.scene_mix(34.0, 34.0, 46.0) as i32,
            c.scene_mix(68.0, 74.0, 76.0) as i32,
        ),
        bottom: Rgb::new(
            c.scene_mix(36.0, 215.0, 70.0) as i32,
            c.scene_mix(112.0, 118.0, 148.0) as i32,
            c.scene_mix(156.0, 110.0, 182.0) as i32,
        ),
    };

    // Keep clouds airy in Alpine pass so Aurora curtains stay prominent.
    let density = c.world_vis * c.scene_mix(0.44, 0.56, 0.26);
    let wrap_w = (c.w + 140) as f32;

    for i in 0..NUM_CLOUDS {
        let id = (i as u32 + 31) * 11;
        let near_layer = i >= NUM_CLOUDS / 2;

        let speed = if near_layer { 4.2 } else { 1.9 };
        let parallax = if near_layer { 11.0 } else { 5.0 };
        let start_x = hash_f(id) * wrap_w;
        let base_y = (if near_layer {
            44.0 + hash_f(id + 1) * 28.0
        } else {
            16.0 + hash_f(id + 1) * 24.0
        } * c.sky_scale) as i32;

        let raw_x = start_x - c.t * speed - c.curve_drift * parallax;
        let cx = wrap_f(raw_x, wrap_w) as i32 - 70;

        let rx = if near_layer {
            20 + (hash_f(id + 2) * 14.0) as i32
        } else {
            15 + (hash_f(id + 2) * 10.0) as i32
        };
        let ry = if near_layer {
            5 + (hash_f(id + 3) * 3.0) as i32
        } else {
            3 + (hash_f(id + 3) * 2.0) as i32
        };
        let a = density * if near_layer { 1.0 } else { 0.72 };

        // Three overlapping puffs form a stratified Amiga cloud bank.
        draw_cloud_puff(
            c,
            fb,
            CloudPuff {
                cx: cx - rx / 2,
                cy: base_y + 1,
                rx: (rx * 3) / 4,
                ry: (ry * 4) / 5,
            },
            pal,
            a * 0.85,
        );
        draw_cloud_puff(
            c,
            fb,
            CloudPuff {
                cx: cx + rx / 2,
                cy: base_y + 1,
                rx: (rx * 2) / 3,
                ry: (ry * 4) / 5,
            },
            pal,
            a * 0.85,
        );
        draw_cloud_puff(
            c,
            fb,
            CloudPuff {
                cx,
                cy: base_y - 1,
                rx,
                ry,
            },
            pal,
            a,
        );
    }
}
