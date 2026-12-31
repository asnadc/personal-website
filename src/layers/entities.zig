//! Dynamic entity layers (7, 10, 11): upper-sky bird flock with articulated
//! wings, gentle drifting Alpine snow, and third-person flying hover-glider.

const color = @import("../color.zig");
const config = @import("../config.zig");
const fb_mod = @import("../fb.zig");
const math = @import("../math.zig");
const scene = @import("../scene.zig");

const NearBird = struct {
    fx1: f32,
    fx2: f32,
    ax1: f32,
    ax2: f32,
    ph: f32,
};

const near_birds = [5]NearBird{
    .{ .fx1 = 0.17, .fx2 = 0.31, .ax1 = 28.0, .ax2 = 14.0, .ph = 0.4 },
    .{ .fx1 = 0.21, .fx2 = 0.27, .ax1 = 34.0, .ax2 = 12.0, .ph = 2.1 },
    .{ .fx1 = 0.14, .fx2 = 0.35, .ax1 = 30.0, .ax2 = 16.0, .ph = 4.3 },
    .{ .fx1 = 0.24, .fx2 = 0.19, .ax1 = 36.0, .ax2 = 11.0, .ph = 1.2 },
    .{ .fx1 = 0.19, .fx2 = 0.29, .ax1 = 32.0, .ax2 = 15.0, .ph = 5.1 },
};

const bird_flap = [config.num_birds]f32{ 4.0, 4.6, 5.0, 4.3, 5.3, 5.8, 6.4 };
const bird_glide = [config.num_birds]f32{ 0.56, 0.72, 0.64, 0.81, 0.69, 0.85, 0.61 };

/// Layer 7: organic splitting/merging bird flock with lighting-aware underside.
pub fn drawBirds(c: *const scene.FrameCtx, fb: *fb_mod.Framebuffer) void {
    const birds_vis = c.birds_vis * (1.0 - c.weights.alpine * 0.85);
    if (birds_vis <= 0.01) return;

    const base_body = c.sceneMixColor(
        .{ .r = 10.0, .g = 26.0, .b = 48.0 },
        .{ .r = 26.0, .g = 14.0, .b = 34.0 },
        .{ .r = 12.0, .g = 30.0, .b = 52.0 },
    );
    const base_rim = c.sceneMixColor(
        .{ .r = 74.0, .g = 202.0, .b = 244.0 },
        .{ .r = 250.0, .g = 170.0, .b = 96.0 },
        .{ .r = 96.0, .g = 234.0, .b = 216.0 },
    );

    const wrap_main: f32 = @floatFromInt(c.w + 160);
    const flock_x = math.wrapF(48.0 + c.t * 14.0 - c.curve_drift * 10.0, wrap_main) - 80.0;
    const flock_y = 32.0 * c.sky_scale + math.fastSin(c.t * 0.28) * 6.0 * c.sky_scale;

    const wrap_far: f32 = @floatFromInt(c.w + 110);
    const sun_inv_w2 = 1.0 / ((58.0 * c.w_scale) * (58.0 * c.w_scale) + 1.0);

    for (0..@as(usize, config.num_birds)) |iu| {
        const i: i32 = @intCast(iu);
        const flap = bird_flap[iu];
        const glide = bird_glide[iu];
        const id: u32 = @as(u32, @intCast(i + 17)) * 5;
        const phase = math.hashF(id + 3) * config.tau;
        const near_bird = i < 5;

        var bx: f32 = 0.0;
        var by: f32 = 0.0;
        var span: i32 = 0;
        var alpha: f32 = 0.0;
        var effort: f32 = 0.0;

        if (near_bird) {
            const nb = near_birds[iu];
            const t1 = c.t * nb.fx1 + nb.ph;
            const t2 = c.t * nb.fx2 + nb.ph * 1.7;
            const rel_x = math.fastSin(t1) * nb.ax1 + math.fastSin(t2) * nb.ax2;
            const rel_y = math.fastSin(c.t * (0.31 + @as(f32, @floatFromInt(i)) * 0.07) + phase) * 9.5 +
                math.fastSin(c.t * 0.68 + nb.ph) * 3.5;

            bx = math.wrapF(flock_x + rel_x + 80.0, wrap_main) - 80.0;
            by = flock_y + rel_y * c.sky_scale;
            span = if (i == 0) 5 else if (i <= 2) 4 else 3;
            const base_a: f32 = if (i == 0) 0.90 else if (span >= 4) 0.82 else 0.72;
            alpha = base_a * birds_vis;
            effort = math.fastSin(t1 + config.frac_pi_2) * 0.65;
        } else {
            const fi = i - 5;
            const speed: f32 = if (fi == 0) -5.8 else 7.4;
            const start_x = math.hashF(id + 1) * wrap_far;
            const base_y = (14.0 + math.hashF(id + 2) * 20.0) * c.sky_scale;
            bx = math.wrapF(start_x + c.t * speed - c.curve_drift * 4.0, wrap_far) - 55.0;
            by = base_y + math.fastSin(c.t * 0.55 + phase) * 3.0 * c.sky_scale;
            span = if (fi == 0) 2 else 3;
            alpha = (if (fi == 0) @as(f32, 0.48) else @as(f32, 0.58)) * birds_vis;
        }

        const glide_env = math.fastSin(c.t * glide + phase * 1.3) + effort * 0.45;
        const flap_amp = 0.22 + 0.78 * math.smoothstep(-0.15, 0.45, glide_env);

        const beat_in = math.fastSin(c.t * flap + phase) * flap_amp;
        const beat_out = math.fastSin(c.t * flap + phase - 0.65) * flap_amp;

        const cx = math.roundI(bx);
        const cy = math.roundI(by - beat_in * (if (near_bird) @as(f32, 0.65) else @as(f32, 0.35)));
        if (cx < -8 or cx >= c.w + 8 or cy < 2 or cy >= c.horizon - 3) continue;

        const horiz_k = math.clampF(@as(f32, @floatFromInt(cy)) / @as(f32, @floatFromInt(c.horizon)), 0.0, 1.0);
        var sun_prox: f32 = 0.0;
        if (c.weights.coast > 0.01) {
            const sdx = bx - c.sun_x;
            sun_prox = (1.0 / (1.0 + sdx * sdx * sun_inv_w2)) * c.weights.coast;
        }

        const body = base_body.scale(1.0 - sun_prox * 0.32).toRgb();
        const rim = color.lerpColor(base_rim, .{ .r = 255.0, .g = 224.0, .b = 148.0 }, sun_prox * 0.75).toRgb();

        const wing_open = 0.74 + 0.26 * math.clampF(0.5 - 0.5 * beat_in, 0.0, 1.0);
        const light_k = math.minF((0.48 + 0.52 * horiz_k + sun_prox * 0.42) * wing_open, 1.25);

        fb.blendAlphaRgb(cx, cy, body, alpha);
        if (span >= 4) {
            fb.blendAlphaRgb(cx + 1, cy, body, alpha);
            const belly_a = 0.28 * light_k * alpha;
            fb.blendAlphaRgb(cx, cy + 1, rim, belly_a);
            fb.blendAlphaRgb(cx + 1, cy + 1, rim, belly_a * 0.85);
        } else if (near_bird or sun_prox > 0.35) {
            fb.blendAlphaRgb(cx, cy + 1, rim, 0.22 * light_k * alpha);
        }

        var prev_wy: i32 = 0;
        var w: i32 = 1;
        while (w <= span) : (w += 1) {
            const wf = @as(f32, @floatFromInt(w)) / @as(f32, @floatFromInt(span));
            const arch = -1.35 * (4.0 * wf * (1.0 - wf)) + 0.30 * wf * wf;
            const inner_k = wf * (1.0 - 0.40 * wf);
            const outer_k = wf * wf;
            const wy_f = arch +
                (beat_in * inner_k * 0.55 + beat_out * outer_k * 0.75) *
                    @as(f32, @floatFromInt(span)) * 0.52;
            const wy = math.roundI(wy_f);
            if (cy + wy >= c.horizon - 2) continue;

            const lx = cx - w;
            const rx = if (span >= 4) cx + 1 + w else cx + w;

            if (math.absI(wy - prev_wy) > 1) {
                const mid_y = cy + @divTrunc(prev_wy + wy, 2);
                fb.blendAlphaRgb(lx, mid_y, body, alpha * 0.62);
                fb.blendAlphaRgb(rx, mid_y, body, alpha * 0.62);
            }
            prev_wy = wy;

            const tip_a = if (w == span) alpha * 0.85 else alpha;
            fb.blendAlphaRgb(lx, cy + wy, body, tip_a);
            fb.blendAlphaRgb(rx, cy + wy, body, tip_a);

            if (w <= 2 and (span >= 4 or (w == 1 and (near_bird or sun_prox > 0.25)))) {
                const ra = (if (w == 1) @as(f32, 0.38) else @as(f32, 0.24)) * light_k * alpha;
                fb.blendAlphaRgb(lx, cy + wy + 1, rim, ra);
                fb.blendAlphaRgb(rx, cy + wy + 1, rim, ra);
            }
        }
    }
}

/// Layer 10: gentle drifting snow particles active in the Aurora Alpine scene.
pub fn drawSnow(c: *const scene.FrameCtx, fb: *fb_mod.Framebuffer) void {
    if (c.weights.alpine <= 0.01) return;

    var i: i32 = 0;
    while (i < config.num_snow) : (i += 1) {
        const id: u32 = @as(u32, @intCast(i + 53)) * 7;
        const x0 = math.hashF(id) * @as(f32, @floatFromInt(c.w));
        const y0 = math.hashF(id + 1) * @as(f32, @floatFromInt(c.h));
        const spd = 18.0 + math.hashF(id + 2) * 26.0;
        const drift = math.fastSin(c.t * 1.2 + math.hashF(id + 3) * config.tau) * 14.0;

        const sx: i32 = @intFromFloat(math.wrapF(x0 + drift - c.journey_t * 12.0, @floatFromInt(c.w)));
        const sy: i32 = @intFromFloat(math.wrapF(y0 + c.t * spd, @floatFromInt(c.h)));

        const a = (0.40 + 0.35 * math.hashF(id + 4)) * c.weights.alpine;
        fb.blendAlpha(sx, sy, 210, 240, 255, a);
    }
}

/// Layer 11: retro-futuristic flying hover-glider (rear 3rd-person view).
pub fn drawVehicle(c: *const scene.FrameCtx, fb: *fb_mod.Framebuffer) void {
    const enter = c.ship_enter;
    if (enter <= 0.001) return;

    const thr = c.throttle;
    const boost = math.maxF(thr, 0.0);
    const brake = math.maxF(-thr, 0.0);

    const bob = math.fastSin(c.t * 2.5) * (2.2 - boost * 0.45);
    const steer_scale = math.lerpF(0.75, 1.0, c.w_scale);
    const raw_dx = (c.curve * 15.0 + math.fastSin(c.t * 0.85) * 5.0) * c.w_scale +
        c.steer * 24.0 * steer_scale;
    const half_w_f: f32 = @floatFromInt(@divTrunc(c.w, 2));
    const max_dx = math.maxF(half_w_f - 22.0, 8.0);

    const ship_target_y = @as(f32, @floatFromInt(c.horizon)) +
        c.ground_h * (44.0 / config.base_ground_h) - thr * 4.5;
    const cx_f = half_w_f + math.clampF(raw_dx, -max_dx, max_dx);
    const cy_f = math.lerpF(@floatFromInt(c.h + 24), ship_target_y, enter) + bob;

    const cx = math.roundI(cx_f);
    const cy = math.roundI(cy_f);
    const bank = c.curve * 0.24 + c.steer * 0.16;

    // Soft ground shadow underneath the craft.
    const shadow_y = math.roundI(math.lerpF(@floatFromInt(c.h + 28), ship_target_y + 19.0, enter));
    const shadow_w: i32 = @intFromFloat(17.0 - bob * 0.5 - thr * 1.5);
    var dy: i32 = -2;
    while (dy <= 2) : (dy += 1) {
        const row_w = shadow_w - math.absI(dy) * 4;
        var dx = -row_w;
        while (dx <= row_w) : (dx += 1) {
            fb.blendAlpha(cx + dx, shadow_y + dy, 0, 4, 14, 0.36 * enter);
        }
    }

    // Soft aerodynamic wingtip contrails curving with flight path and speed.
    const trail_len: i32 = 15 + @as(i32, @intFromFloat(boost * 7.0 - brake * 5.0));
    const trail_base = (0.34 + boost * 0.16 - brake * 0.14) * enter;
    const trail_step_y = 0.85 + boost * 0.15;
    var side: i32 = -1;
    while (side <= 1) : (side += 2) {
        const tip_x = cx_f + @as(f32, @floatFromInt(side * 19));
        const tip_y = cy_f + 4.5 + @as(f32, @floatFromInt(side * 19)) * bank;

        var s: i32 = 1;
        while (s <= trail_len) : (s += 1) {
            const u = @as(f32, @floatFromInt(s)) / @as(f32, @floatFromInt(trail_len));
            const fade = (1.0 - u) * (1.0 - u) * trail_base;
            const px: i32 = @intFromFloat(tip_x - (c.curve + c.steer * 0.6) * u * u * 7.5 +
                @as(f32, @floatFromInt(side)) * u * 2.5);
            const py: i32 = @intFromFloat(tip_y + @as(f32, @floatFromInt(s)) * trail_step_y);
            fb.blendAlpha(px, py, 160, 232, 255, fade);
            if (s < @divTrunc(trail_len, 2)) {
                fb.blendAlpha(px - side, py, 120, 210, 250, fade * 0.55);
            }
        }
    }

    // Swept delta wings with banking tilt and braking trim.
    var dx: i32 = -20;
    while (dx <= 20) : (dx += 1) {
        const adx = math.absI(dx);
        const tilt_y: i32 = @intFromFloat(@as(f32, @floatFromInt(dx)) * bank);
        const wy_top = cy - 1 + @divTrunc(adx, 5) + tilt_y;
        const wy_bot = cy + 3 + @divTrunc(adx, 8) + tilt_y;

        var y = wy_top;
        while (y <= wy_bot) : (y += 1) {
            var col: color.Rgb = .{ .r = 24, .g = 52, .b = 88 };
            if (adx >= 17) {
                col = .{ .r = 40, .g = 225, .b = 255 };
            } else if (y == wy_top) {
                col = .{ .r = 120, .g = 215, .b = 250 };
            } else if (y == wy_bot) {
                if (brake > 0.05 and adx >= 6 and adx <= 15) {
                    col = .{
                        .r = 12 + @as(i32, @intFromFloat(195.0 * brake)),
                        .g = 26 + @as(i32, @intFromFloat(72.0 * brake)),
                        .b = 52 + @as(i32, @intFromFloat(32.0 * brake)),
                    };
                } else {
                    col = .{ .r = 12, .g = 26, .b = 52 };
                }
            }
            fb.putPxRgb(cx + dx, y, col);
        }
    }

    // Central fuselage body.
    var fdy: i32 = -5;
    while (fdy <= 4) : (fdy += 1) {
        const hw = math.maxI(if (fdy < 0) 6 + fdy else 7 - @divTrunc(fdy, 2), 2);
        var fdx = -hw;
        while (fdx <= hw) : (fdx += 1) {
            const adx = math.absI(fdx);
            const col: color.Rgb = if (adx <= 1 and fdy <= 0)
                .{ .r = 170, .g = 235, .b = 255 }
            else if (fdy >= 3)
                .{ .r = 18, .g = 34, .b = 64 }
            else
                .{ .r = 46, .g = 88, .b = 132 };
            fb.putPxRgb(cx + fdx, cy + fdy, col);
        }
    }

    // Glossy cockpit canopy.
    var cdy: i32 = -4;
    while (cdy <= -1) : (cdy += 1) {
        const hw: i32 = if (cdy == -4) 2 else 3;
        var cdx = -hw;
        while (cdx <= hw) : (cdx += 1) {
            const col: color.Rgb = if (cdx == -1 and cdy <= -2)
                .{ .r = 110, .g = 230, .b = 255 }
            else
                .{ .r = 10, .g = 32, .b = 66 };
            fb.putPxRgb(cx + cdx, cy + cdy, col);
        }
    }

    // Twin rear ion thrusters with boost afterburner plumes and brake dimming.
    const pulse = (0.88 + 0.12 * math.fastSin(c.t * 7.5)) *
        (1.0 + math.absF(c.steer) * 0.12) *
        (1.0 + boost * 0.55 - brake * 0.45);
    const plume_len: i32 = if (boost > 0.02) 3 + @as(i32, @intFromFloat(boost * 11.0)) else 0;
    const glow_y1: i32 = 3 + @as(i32, @intFromFloat(boost * 3.0));

    side = -1;
    while (side <= 1) : (side += 2) {
        const tx = cx + side * 4;
        const ty = cy + 3 + @as(i32, @intFromFloat(@as(f32, @floatFromInt(side * 4)) * bank));

        fb.putPx(
            tx,
            ty,
            @as(i32, @intFromFloat(math.lerpF(200.0, 255.0, boost))) - @as(i32, @intFromFloat(65.0 * brake)),
            @as(i32, @intFromFloat(math.lerpF(248.0, 255.0, boost))) - @as(i32, @intFromFloat(45.0 * brake)),
            255 - @as(i32, @intFromFloat(30.0 * brake)),
        );
        fb.putPx(
            tx + side,
            ty,
            90 + @as(i32, @intFromFloat(95.0 * boost)) - @as(i32, @intFromFloat(35.0 * brake)),
            220 + @as(i32, @intFromFloat(35.0 * boost)) - @as(i32, @intFromFloat(40.0 * brake)),
            255 - @as(i32, @intFromFloat(25.0 * brake)),
        );

        if (plume_len > 0) {
            const sway_k = (c.curve + c.steer * 0.6) * 3.2;
            var py_off: i32 = 1;
            while (py_off <= plume_len) : (py_off += 1) {
                const u = @as(f32, @floatFromInt(py_off)) / @as(f32, @floatFromInt(plume_len + 1));
                const k = (1.0 - u) * (1.0 - u) * boost * enter *
                    (0.90 + 0.10 * math.fastSin(c.t * 12.0 + @as(f32, @floatFromInt(py_off + side))));
                const px = tx - @as(i32, @intFromFloat(sway_k * u * u));
                const py = ty + py_off;

                fb.blendAdd(
                    px,
                    py,
                    @intFromFloat(165.0 * k),
                    @intFromFloat(235.0 * k),
                    @intFromFloat(255.0 * k),
                );
                if (u < 0.65) {
                    const edge_k = k * 0.55;
                    const edge_c: color.Rgb = .{
                        .r = @intFromFloat(45.0 * edge_k),
                        .g = @intFromFloat(175.0 * edge_k),
                        .b = @intFromFloat(245.0 * edge_k),
                    };
                    fb.blendAddRgb(px - 1, py, edge_c);
                    fb.blendAddRgb(px + 1, py, edge_c);
                }
            }
        }

        var gy: i32 = -2;
        while (gy <= glow_y1) : (gy += 1) {
            var gx: i32 = -2;
            while (gx <= 2) : (gx += 1) {
                const d2: f32 = @floatFromInt(gx * gx + gy * gy);
                const glow = (1.0 / (1.0 + d2 * 0.75)) * pulse * enter;
                fb.blendAdd(
                    tx + gx,
                    ty + gy,
                    @intFromFloat((35.0 + 55.0 * boost) * glow),
                    @intFromFloat((145.0 + 45.0 * boost) * glow),
                    @intFromFloat(205.0 * glow),
                );
            }
        }
    }
}
