//! Sky rendering layers (1-5): biome-blended sky gradient + Amiga copperbars,
//! 3D starfield + shooting stars, Alpine aurora curtains, Sunset Coast disk,
//! and stratified two-plane parallax clouds.

const color = @import("../color.zig");
const config = @import("../config.zig");
const fb_mod = @import("../fb.zig");
const math = @import("../math.zig");
const scene = @import("../scene.zig");

const CopperBar = struct {
    y: f32,
    col: color.Rgb8,
};

const CloudPuff = struct {
    cx: i32,
    cy: i32,
    rx: i32,
    ry: i32,
    top: color.Rgb,
    bot: color.Rgb,
    alpha: f32,
};

fn drawShootingStars(c: scene.FrameCtx, fb: *fb_mod.Framebuffer, vis: f32) void {
    if (vis <= 0.05) return;

    const period: f32 = 7.5;
    const idx = math.floorI(c.t / period);
    const local_t = c.t - @as(f32, @floatFromInt(idx)) * period;
    if (local_t > 0.85) return;

    const u = local_t / 0.85;
    const fade = math.fastSin(u * config.pi) * vis;
    if (fade <= 0.01) return;

    const seed: u32 = @as(u32, @bitCast(idx +% 11)) *% 19;
    const x0 = (50.0 + math.hashF(seed) * 210.0) * c.w_scale;
    const y0 = (10.0 + math.hashF(seed +% 1) * 26.0) * c.sky_scale;
    const dir: f32 = if ((math.hashU32(seed +% 2) & 1) != 0) 1.0 else -1.0;

    const head_x = x0 + dir * u * 54.0 * c.w_scale;
    const head_y = y0 + u * 22.0 * c.sky_scale;

    var s: i32 = 0;
    while (s < 14) : (s += 1) {
        const sf = 1.0 - @as(f32, @floatFromInt(s)) / 14.0;
        const px: i32 = @intFromFloat(head_x - dir * @as(f32, @floatFromInt(s)) * 1.4);
        const py: i32 = @intFromFloat(head_y - @as(f32, @floatFromInt(s)) * 0.57);
        if (py >= c.horizon - 8) continue;

        const k = sf * sf * fade;
        fb.blendAdd(
            px,
            py,
            @intFromFloat(160.0 * k),
            @intFromFloat(225.0 * k),
            @intFromFloat(255.0 * k),
        );
    }
}

fn drawCloudPuffImpl(
    c: scene.FrameCtx,
    fb: *fb_mod.Framebuffer,
    cx: i32,
    cy: i32,
    rx: i32,
    ry: i32,
    alpha: f32,
    tr: i32,
    tg: i32,
    tb: i32,
    br: i32,
    bg: i32,
    bb: i32,
) void {
    if (cx + rx < 0 or cx - rx >= c.w or cy + ry < 0 or cy - ry >= c.horizon) return;

    const inv_rx2 = 1.0 / @as(f32, @floatFromInt(rx * rx));
    const inv_ry2 = 1.0 / @as(f32, @floatFromInt(ry * ry));

    const dy_min = if (cy - ry < 0) -cy else -ry;
    const dy_max = if (cy + ry >= c.horizon - 2) c.horizon - 3 - cy else ry;
    const dx_min = if (cx - rx < 0) -cx else -rx;
    const dx_max = if (cx + rx >= c.w) c.w - 1 - cx else rx;

    const top_f: color.ColorF = .{
        .r = @floatFromInt(tr),
        .g = @floatFromInt(tg),
        .b = @floatFromInt(tb),
    };
    const bot_f: color.ColorF = .{
        .r = @floatFromInt(br),
        .g = @floatFromInt(bg),
        .b = @floatFromInt(bb),
    };

    var dy = dy_min;
    while (dy <= dy_max) : (dy += 1) {
        const y = cy + dy;
        const ny = @as(f32, @floatFromInt(dy + ry)) / @as(f32, @floatFromInt(ry * 2 + 1));
        const ny2 = ny * ny;
        const dy2 = @as(f32, @floatFromInt(dy * dy)) * inv_ry2;

        // Vertical gradient: shadowed upper body -> horizon-lit underside.
        const col = color.lerpColor(top_f, bot_f, ny2).toRgb();

        var dx = dx_min;
        while (dx <= dx_max) : (dx += 1) {
            const d2 = @as(f32, @floatFromInt(dx * dx)) * inv_rx2 + dy2;
            if (d2 >= 1.0) continue;
            const a = alpha * math.clampF((1.0 - d2) * 1.65, 0.0, 1.0);
            fb.blendAlphaRgb(cx + dx, y, col, a);
        }
    }
}

inline fn drawCloudPuff(c: scene.FrameCtx, fb: *fb_mod.Framebuffer, p: CloudPuff) void {
    drawCloudPuffImpl(
        c,
        fb,
        p.cx,
        p.cy,
        p.rx,
        p.ry,
        p.alpha,
        p.top.r,
        p.top.g,
        p.top.b,
        p.bot.r,
        p.bot.g,
        p.bot.b,
    );
}

/// Layer 1: biome-blended sky gradient, horizon glow, 4 Amiga copperbars,
/// and 4x4 Bayer ordered dithering.
pub fn drawSky(c: scene.FrameCtx, fb: *fb_mod.Framebuffer) void {
    const sy = c.sky_scale;
    const bars = [4]CopperBar{
        .{ .y = (34.0 + math.fastSin(c.t * 0.95) * 20.0) * sy, .col = .{ .r = 10, .g = 75, .b = 220 } },
        .{ .y = (46.0 + math.fastSin(c.t * 0.95 + 0.9) * 22.0) * sy, .col = .{ .r = 0, .g = 175, .b = 255 } },
        .{ .y = (58.0 + math.fastSin(c.t * 0.95 + 1.8) * 20.0) * sy, .col = .{ .r = 90, .g = 235, .b = 255 } },
        .{ .y = (70.0 + math.fastSin(c.t * 0.65 + 2.7) * 16.0) * sy, .col = .{ .r = 35, .g = 95, .b = 200 } },
    };
    const half_h = 10.5 * sy;

    const copper_strength = math.lerpF(1.0, c.sceneMix(0.34, 0.12, 0.08), c.world_vis);
    const hg_col = color.lerpColor(
        .{ .r = 42.0, .g = 175.0, .b = 215.0 },
        c.sceneMixColor(
            .{ .r = 54.0, .g = 175.0, .b = 195.0 },
            .{ .r = 165.0, .g = 88.0, .b = 76.0 },
            .{ .r = 48.0, .g = 165.0, .b = 210.0 },
        ),
        c.world_vis,
    );
    const hg_band = math.maxI(@intFromFloat(18.0 * sy), 18);

    var y: i32 = 0;
    while (y <= c.horizon) : (y += 1) {
        const ny = @as(f32, @floatFromInt(y)) / @as(f32, @floatFromInt(c.horizon));
        const ny2 = ny * ny;

        const sky_c: color.ColorF = .{
            .r = c.sceneMix(4.0 + ny2 * 26.0, 14.0 + ny2 * 96.0, 2.0 + ny2 * 14.0),
            .g = c.sceneMix(14.0 + ny2 * 88.0, 12.0 + ny2 * 48.0, 10.0 + ny2 * 52.0),
            .b = c.sceneMix(34.0 + ny * 108.0, 46.0 + ny * 68.0, 28.0 + ny * 86.0),
        };

        var s = color.lerpColor(
            .{ .r = 2.0 + ny2 * 10.0, .g = 8.0 + ny2 * 52.0, .b = 24.0 + ny * 96.0 },
            sky_c,
            c.world_vis,
        ).toRgb();

        const dist_h = c.horizon - y;
        if (dist_h < hg_band) {
            var hg = 1.0 - @as(f32, @floatFromInt(dist_h)) / @as(f32, @floatFromInt(hg_band));
            hg = hg * hg * hg;
            s.addAssign(hg_col.scale(hg).toRgb());
        }

        if (copper_strength > 0.02) {
            for (bars) |bar| {
                const dy = math.absF(@as(f32, @floatFromInt(y)) - bar.y);
                if (dy < half_h) {
                    const k = 1.0 - (dy / half_h);
                    const body = k * k * copper_strength;
                    const spec = body * k * k;
                    s.r += @intFromFloat(@as(f32, @floatFromInt(bar.col.r)) * body + 95.0 * spec);
                    s.g += @intFromFloat(@as(f32, @floatFromInt(bar.col.g)) * body + 120.0 * spec);
                    s.b += @intFromFloat(@as(f32, @floatFromInt(bar.col.b)) * body + 130.0 * spec);
                }
            }
        }

        const scan = color.scanFactor(y);
        const brow = color.bayer[@intCast(y & 3)];
        const tile = [4]u32{
            color.Abgr.fromScannedRgbVal(s.addScalar(brow[0]), scan).toU32(),
            color.Abgr.fromScannedRgbVal(s.addScalar(brow[1]), scan).toU32(),
            color.Abgr.fromScannedRgbVal(s.addScalar(brow[2]), scan).toU32(),
            color.Abgr.fromScannedRgbVal(s.addScalar(brow[3]), scan).toU32(),
        };

        const row = fb.row(y);
        for (row, 0..) |*px, x| {
            px.* = tile[x & 3];
        }
    }
}

/// Layer 2: 3D perspective starfield with boost-reactive streaks + shooting stars.
pub fn drawStars(c: scene.FrameCtx, fb: *fb_mod.Framebuffer) void {
    const star_vis = math.lerpF(1.0, c.sceneMix(0.55, 0.18, 0.85), c.world_vis);
    const cx: f32 = @floatFromInt(@divTrunc(c.w, 2));
    const cy = @as(f32, @floatFromInt(c.horizon)) - 16.0 * c.sky_scale;
    const sx_k = 95.0 * c.w_scale;
    const sy_k = 65.0 * c.sky_scale;
    const boost = math.maxF(c.throttle, 0.0);
    const streak_step = 0.016 * (1.0 + boost * 0.85);
    const streak_n: i32 = if (boost > 0.25) 4 else 3;

    var i: i32 = 0;
    while (i < config.num_stars) : (i += 1) {
        const id: u32 = @as(u32, @intCast(i + 1)) * 3;
        const sx0 = (math.hashF(id) - 0.5) * 2.4;
        const sy0 = (math.hashF(id + 1) - 0.5) * 1.4;
        const z0 = math.hashF(id + 2);

        const speed = 0.20 + @as(f32, @floatFromInt(i & 3)) * 0.05;
        var pz = z0 - c.journey_t * speed;
        pz -= @as(f32, @floatFromInt(math.floorI(pz)));
        pz += 0.03;

        var bright = 1.03 - pz;
        bright = bright * bright * star_vis;

        var s: i32 = 0;
        while (s < streak_n) : (s += 1) {
            const tz = pz + @as(f32, @floatFromInt(s)) * streak_step;
            const px: i32 = @intFromFloat(cx + (sx0 / tz) * sx_k);
            const py: i32 = @intFromFloat(cy + (sy0 / tz) * sy_k);
            if (py >= c.horizon) continue;

            const fade: f32 = switch (s) {
                0 => 1.0,
                1 => 0.48,
                2 => 0.22,
                else => 0.12 * boost,
            };

            fb.blendAdd(
                px,
                py,
                @intFromFloat(150.0 * bright * fade),
                @intFromFloat(215.0 * bright * fade),
                @intFromFloat(245.0 * bright * fade),
            );
        }
    }

    drawShootingStars(c, fb, (c.weights.valley * 0.75 + c.weights.alpine) * c.world_vis);
}

/// Layer 3: undulating dual-curtain aurora borealis active in the Alpine biome.
pub fn drawAurora(c: scene.FrameCtx, fb: *fb_mod.Framebuffer) void {
    if (c.weights.alpine <= 0.01) return;

    const sy = c.sky_scale;
    const band1_lo = 14.0 * sy;
    const band1_hi = 26.0 * sy;
    const band2_lo = 10.0 * sy;
    const band2_hi = 22.0 * sy;
    const inv_b1_lo = 1.0 / band1_lo;
    const inv_b1_hi = 1.0 / band1_hi;
    const inv_b2_lo = 1.0 / band2_lo;
    const inv_b2_hi = 1.0 / band2_hi;
    const alp_b2 = 55.0 * c.weights.alpine;
    const y_limit = c.horizon - 12;
    if (y_limit <= 6) return;

    var x: i32 = 0;
    while (x < c.w) : (x += 1) {
        const fx = @as(f32, @floatFromInt(x)) * 0.025;
        const wave1 = (math.fastSin(fx * 1.4 + c.t * 0.38) * 14.0 +
            math.fastSin(fx * 3.1 - c.t * 0.24) * 6.0) * sy;
        const wave2 = math.fastSin(fx * 1.9 - c.t * 0.31 + 2.0) * 11.0 * sy;

        const base_y1 = 30.0 * sy + wave1;
        const base_y2 = 46.0 * sy + wave2;
        const shimmer_alp = (0.65 + 0.35 * math.fastSin(fx * 4.5 + c.t * 0.7)) * c.weights.alpine;

        const y_min = math.maxI(math.floorI(math.minF(base_y1 - band1_lo, base_y2 - band2_lo)), 6);
        const y_max = math.minI(math.floorI(math.maxF(base_y1 + band1_hi, base_y2 + band2_hi)) + 1, y_limit);
        if (y_min >= y_max) continue;

        var y = y_min;
        while (y < y_max) : (y += 1) {
            const d1 = @as(f32, @floatFromInt(y)) - base_y1;
            const d2 = @as(f32, @floatFromInt(y)) - base_y2;

            const a1: f32 = if (d1 > -band1_lo and d1 < band1_hi)
                1.0 - (if (d1 < 0.0) (-d1 * inv_b1_lo) else (d1 * inv_b1_hi))
            else
                0.0;
            const a2: f32 = if (d2 > -band2_lo and d2 < band2_hi)
                1.0 - (if (d2 < 0.0) (-d2 * inv_b2_lo) else (d2 * inv_b2_hi))
            else
                0.0;

            const intensity = (a1 * a1 * 0.75 + a2 * a2 * 0.55) * shimmer_alp;
            if (intensity <= 0.02) continue;

            const px = fb.at(y, x);
            px.* = color.Abgr.fromU32(px.*).blendAdd(
                @intFromFloat(18.0 * intensity),
                @intFromFloat(155.0 * intensity),
                @intFromFloat(135.0 * intensity + a2 * alp_b2),
            ).toU32();
        }
    }
}

/// Layer 4: sunset coast solar disk with horizon glare, 3-stop gradient,
/// animated retro scan-slices, anti-aliased rim, and radial halo.
pub fn drawSunsetSun(c: scene.FrameCtx, fb: *fb_mod.Framebuffer) void {
    if (c.weights.coast <= 0.01) return;

    const sun_x: i32 = @intFromFloat(c.sun_x);
    const rad = math.maxI(@intFromFloat(24.0 * math.lerpF(0.82, 1.0, c.w_scale)), 10);
    const sun_y = c.horizon - @divTrunc(rad * 10, 24);

    const r_f: f32 = @floatFromInt(rad);
    const r2 = r_f * r_f;
    const inv_2r = 1.0 / (2.0 * r_f);
    const halo_rad = rad + 16;
    const halo_span = @as(f32, @floatFromInt(halo_rad * halo_rad)) - r2;

    // Wide low-sun atmospheric glare along the horizon.
    const glare_w = rad * 3;
    const glare_h = math.maxI(@intFromFloat(12.0 * c.sky_scale), 8);
    var gy: i32 = 0;
    while (gy < glare_h) : (gy += 1) {
        const y = c.horizon - gy;
        if (y < 0) break;
        var vy = 1.0 - @as(f32, @floatFromInt(gy)) / @as(f32, @floatFromInt(glare_h));
        vy = vy * vy;
        var dx = -glare_w;
        while (dx <= glare_w) : (dx += 1) {
            const x = sun_x + dx;
            if (x < 0 or x >= c.w) continue;
            const vx = 1.0 - @as(f32, @floatFromInt(math.absI(dx))) / @as(f32, @floatFromInt(glare_w));
            const g = vx * vx * vy * 0.28 * c.weights.coast;
            if (g > 0.005) {
                fb.blendAdd(
                    x,
                    y,
                    @intFromFloat(210.0 * g),
                    @intFromFloat(85.0 * g),
                    @intFromFloat(65.0 * g),
                );
            }
        }
    }

    const y_min = math.maxI(sun_y - halo_rad, 0);
    const x_min = math.maxI(sun_x - halo_rad, 0);
    const x_max = math.minI(sun_x + halo_rad, c.w - 1);
    const disk_r2 = (rad + 1) * (rad + 1);
    const halo_r2 = halo_rad * halo_rad;

    var y = y_min;
    while (y <= c.horizon) : (y += 1) {
        const dy = y - sun_y;
        const dy2 = dy * dy;

        const ny = math.clampF(
            @as(f32, @floatFromInt(y - (sun_y - rad))) / @as(f32, @floatFromInt(rad * 2)),
            0.0,
            1.0,
        );
        const sun_col: color.ColorF = if (ny < 0.5) .{
            .r = 255.0,
            .g = math.lerpF(246.0, 162.0, ny * 2.0),
            .b = math.lerpF(188.0, 68.0, ny * 2.0),
        } else .{
            .r = math.lerpF(255.0, 226.0, (ny - 0.5) * 2.0),
            .g = math.lerpF(162.0, 52.0, (ny - 0.5) * 2.0),
            .b = math.lerpF(68.0, 98.0, (ny - 0.5) * 2.0),
        };

        var slice_alpha: f32 = 1.0;
        if (ny > 0.48) {
            const low = (ny - 0.48) / 0.52;
            const phase = math.wrapF(low * 5.0 - c.t * 0.18, 1.0);
            const gap = 0.08 + low * 0.22;
            if (phase < gap) {
                const edge_s = math.smoothstep(0.0, 0.04, phase) *
                    (1.0 - math.smoothstep(gap - 0.04, gap, phase));
                slice_alpha = 1.0 - edge_s * (0.55 + low * 0.30);
            }
        }

        const scol = sun_col.toRgb();

        var x = x_min;
        while (x <= x_max) : (x += 1) {
            const dx = x - sun_x;
            const d2 = dx * dx + dy2;

            if (d2 <= disk_r2) {
                const aa = math.clampF((r2 - @as(f32, @floatFromInt(d2))) * inv_2r + 0.5, 0.0, 1.0);
                if (aa > 0.0) {
                    fb.blendAlphaRgb(x, y, scol, 0.96 * aa * slice_alpha * c.weights.coast);
                }
                if (aa < 1.0) {
                    const rim = (1.0 - aa) * 0.45 * c.weights.coast;
                    fb.blendAdd(
                        x,
                        y,
                        @intFromFloat(220.0 * rim),
                        @intFromFloat(115.0 * rim),
                        @intFromFloat(70.0 * rim),
                    );
                }
            } else if (d2 <= halo_r2) {
                const h = 1.0 - (@as(f32, @floatFromInt(d2)) - r2) / halo_span;
                const h2 = h * h;
                const halo = (h2 * h * 0.42 + h2 * 0.12) * c.weights.coast;
                fb.blendAdd(
                    x,
                    y,
                    @intFromFloat(225.0 * halo),
                    @intFromFloat(105.0 * halo),
                    @intFromFloat(68.0 * halo),
                );
            }
        }
    }
}

/// Layer 5: stratified two-plane parallax clouds (3 overlapping puffs per bank).
pub fn drawClouds(c: scene.FrameCtx, fb: *fb_mod.Framebuffer) void {
    if (c.world_vis <= 0.01) return;

    const top = c.sceneMixColor(
        .{ .r = 14.0, .g = 34.0, .b = 68.0 },
        .{ .r = 58.0, .g = 34.0, .b = 74.0 },
        .{ .r = 22.0, .g = 46.0, .b = 76.0 },
    ).toRgb();
    const bot = c.sceneMixColor(
        .{ .r = 36.0, .g = 112.0, .b = 156.0 },
        .{ .r = 215.0, .g = 118.0, .b = 110.0 },
        .{ .r = 70.0, .g = 148.0, .b = 182.0 },
    ).toRgb();

    const density = c.world_vis * c.sceneMix(0.44, 0.56, 0.26);
    const wrap_w: f32 = @floatFromInt(c.w + 140);

    var i: i32 = 0;
    while (i < config.num_clouds) : (i += 1) {
        const id: u32 = @as(u32, @intCast(i + 31)) * 11;
        const near_layer = i >= @divTrunc(config.num_clouds, 2);

        const speed: f32 = if (near_layer) 4.2 else 1.9;
        const parallax: f32 = if (near_layer) 11.0 else 5.0;
        const start_x = math.hashF(id) * wrap_w;
        const base_y: i32 = @intFromFloat((if (near_layer)
            (44.0 + math.hashF(id + 1) * 28.0)
        else
            (16.0 + math.hashF(id + 1) * 24.0)) * c.sky_scale);

        const raw_x = start_x - c.t * speed - c.curve_drift * parallax;
        const cx: i32 = @as(i32, @intFromFloat(math.wrapF(raw_x, wrap_w))) - 70;

        const rx: i32 = if (near_layer)
            20 + @as(i32, @intFromFloat(math.hashF(id + 2) * 14.0))
        else
            15 + @as(i32, @intFromFloat(math.hashF(id + 2) * 10.0));
        const ry: i32 = if (near_layer)
            5 + @as(i32, @intFromFloat(math.hashF(id + 3) * 3.0))
        else
            3 + @as(i32, @intFromFloat(math.hashF(id + 3) * 2.0));
        const a = density * (if (near_layer) @as(f32, 1.0) else @as(f32, 0.72));

        drawCloudPuff(c, fb, .{
            .cx = cx - @divTrunc(rx, 2),
            .cy = base_y + 1,
            .rx = @divTrunc(rx * 3, 4),
            .ry = @divTrunc(ry * 4, 5),
            .top = top,
            .bot = bot,
            .alpha = a * 0.85,
        });
        drawCloudPuff(c, fb, .{
            .cx = cx + @divTrunc(rx, 2),
            .cy = base_y + 1,
            .rx = @divTrunc(rx * 2, 3),
            .ry = @divTrunc(ry * 4, 5),
            .top = top,
            .bot = bot,
            .alpha = a * 0.85,
        });
        drawCloudPuff(c, fb, .{
            .cx = cx,
            .cy = base_y - 1,
            .rx = rx,
            .ry = ry,
            .top = top,
            .bot = bot,
            .alpha = a,
        });
    }
}
