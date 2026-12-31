//! Terrain rendering layers (6 and 8): parallax mountain silhouettes (far + near
//! ridges with Alpine snowcaps) and curving perspective ground (intro cyber grid
//! -> synchronized urban street grid + Sunset Coast shimmering ocean).

const color = @import("../color.zig");
const config = @import("../config.zig");
const fb_mod = @import("../fb.zig");
const math = @import("../math.zig");
const scene = @import("../scene.zig");

/// Compact .rodata ridge specification using Rgb8 triples.
const RidgeStyle = struct {
    snow_lo: f32,
    snow_hi: f32,
    snow_mult: f32,
    snow: color.Rgb8,
    val0: color.Rgb8,
    valk: color.Rgb8,
    cst0: color.Rgb8,
    cstk: color.Rgb8,
    alp0: color.Rgb8,
    alpk: color.Rgb8,
};

const far_ridge: RidgeStyle = .{
    .snow_lo = 0.18,
    .snow_hi = 0.45,
    .snow_mult = 1.0,
    .snow = .{ .r = 175, .g = 215, .b = 235 },
    .val0 = .{ .r = 4, .g = 26, .b = 54 },
    .valk = .{ .r = 6, .g = 24, .b = 36 },
    .cst0 = .{ .r = 24, .g = 18, .b = 46 },
    .cstk = .{ .r = 16, .g = 14, .b = 24 },
    .alp0 = .{ .r = 16, .g = 34, .b = 64 },
    .alpk = .{ .r = 14, .g = 24, .b = 34 },
};

const near_ridge: RidgeStyle = .{
    .snow_lo = 0.12,
    .snow_hi = 0.32,
    .snow_mult = 0.8,
    .snow = .{ .r = 150, .g = 198, .b = 224 },
    .val0 = .{ .r = 3, .g = 18, .b = 34 },
    .valk = .{ .r = 4, .g = 14, .b = 22 },
    .cst0 = .{ .r = 16, .g = 12, .b = 30 },
    .cstk = .{ .r = 10, .g = 10, .b = 16 },
    .alp0 = .{ .r = 10, .g = 24, .b = 46 },
    .alpk = .{ .r = 10, .g = 18, .b = 24 },
};

const RidgeColors = struct {
    snow_lo: f32,
    snow_hi: f32,
    snow_mult: f32,
    snow: color.ColorF,
    c0: color.ColorF,
    ck: color.ColorF,

    fn fromStyle(c: *const scene.FrameCtx, st: *const RidgeStyle) RidgeColors {
        return .{
            .snow_lo = st.snow_lo,
            .snow_hi = st.snow_hi,
            .snow_mult = st.snow_mult,
            .snow = st.snow.toF(),
            .c0 = c.sceneMixColor(st.val0.toF(), st.cst0.toF(), st.alp0.toF()),
            .ck = c.sceneMixColor(st.valk.toF(), st.cstk.toF(), st.alpk.toF()),
        };
    }
};

fn drawMountainSpan(
    c: *const scene.FrameCtx,
    fb: *fb_mod.Framebuffer,
    x: i32,
    top_y: i32,
    y_end: i32,
    denom: f32,
    rc: *const RidgeColors,
) void {
    const y_start = math.maxI(top_y, 0);
    const y_stop = math.minI(y_end, c.h - 1);
    if (y_start > y_stop) return;

    const inv_denom = 1.0 / denom;
    const snow_k = c.weights.alpine * rc.snow_mult;
    const has_snow = snow_k > 0.005;

    var y = y_start;
    while (y <= y_stop) : (y += 1) {
        const k = @as(f32, @floatFromInt(y - top_y)) * inv_denom;
        var col = rc.c0.add(rc.ck.scale(k));
        if (has_snow) {
            const snow = snow_k * (1.0 - math.smoothstep(rc.snow_lo, rc.snow_hi, k));
            col = color.lerpColor(col, rc.snow, snow);
        }
        fb.at(y, x).* = color.Abgr.fromScannedRgbVal(col.toRgb(), color.scanFactor(y)).toU32();
    }
}

/// Layer 6: two parallax mountain ridges with Alpine snowcaps and Coast right-side masking.
pub fn drawMountains(c: *const scene.FrameCtx, fb: *fb_mod.Framebuffer) void {
    if (c.world_vis <= 0.001) return;

    const far_col = RidgeColors.fromStyle(c, &far_ridge);
    const near_col = RidgeColors.fromStyle(c, &near_ridge);

    const alp_far_boost = 1.0 + c.weights.alpine * 0.55;
    const alp_near_boost = 1.0 + c.weights.alpine * 0.35;
    const m_h_scale = math.lerpF(1.0, c.sky_scale, 0.35);
    const coast_lo = @as(f32, @floatFromInt(c.w)) * 0.34375;
    const coast_hi = @as(f32, @floatFromInt(c.w)) * 0.625;

    var x: i32 = 0;
    while (x < c.w) : (x += 1) {
        const coast_mask = 1.0 - c.weights.coast * math.smoothstep(coast_lo, coast_hi, @floatFromInt(x));
        const m_scale = c.world_vis * coast_mask * m_h_scale;
        if (m_scale <= 0.02) continue;

        const fx = @as(f32, @floatFromInt(x)) * 0.022 + c.curve_drift * 0.45;
        const h_far = math.maxF(
            (9.0 + math.fastSin(fx * 1.1) * 6.0 + math.fastSin(fx * 2.7 + 1.3) * 3.5 +
                math.fastSin(fx * 5.3 + 0.4) * 1.5) * alp_far_boost,
            2.0,
        );
        const top_far = c.horizon - @as(i32, @intFromFloat(h_far * m_scale));

        const nx = @as(f32, @floatFromInt(x)) * 0.036 + c.curve_drift * 0.95 + 2.1;
        const h_near = math.maxF(
            (5.5 + math.fastSin(nx * 1.3) * 4.2 + math.fastSin(nx * 3.1 + 2.0) * 2.2) *
                alp_near_boost,
            1.5,
        );
        const top_near = c.horizon - @as(i32, @intFromFloat(h_near * m_scale));

        // Draw only the visible upper portion of the far ridge (no overdraw).
        const far_end = math.minI(top_near - 1, c.horizon);
        drawMountainSpan(c, fb, x, top_far, far_end, h_far * m_scale + 1.0, &far_col);
        drawMountainSpan(c, fb, x, top_near, c.horizon, h_near * m_scale + 1.0, &near_col);
    }
}

/// Layer 8: curving perspective ground morphing from intro cyber grid into a
/// synchronized urban street grid and Sunset Coast shimmering ocean.
pub fn drawGround(c: *const scene.FrameCtx, fb: *fb_mod.Framebuffer) void {
    const sway = math.fastSin(c.t * 0.4) * 1.4 * (1.0 - c.world_vis);
    const travel = c.journey_t * config.travel_speed;

    const hg_pal = c.sceneMixColor(
        .{ .r = 22.0, .g = 95.0, .b = 145.0 },
        .{ .r = 85.0, .g = 46.0, .b = 54.0 },
        .{ .r = 32.0, .g = 95.0, .b = 145.0 },
    );
    const edge_tint = c.sceneMixColor(
        .{ .r = 24.0, .g = 155.0, .b = 195.0 },
        .{ .r = 185.0, .g = 115.0, .b = 95.0 },
        .{ .r = 95.0, .g = 215.0, .b = 245.0 },
    );
    const dash_tint = c.sceneMixColor(
        .{ .r = 18.0, .g = 110.0, .b = 150.0 },
        .{ .r = 140.0, .g = 90.0, .b = 80.0 },
        .{ .r = 70.0, .g = 165.0, .b = 200.0 },
    );

    const blend_cyber = c.world_vis < 1.0;
    const has_coast = c.weights.coast > 0.0;
    const depth_k = config.depth_base * c.cam_scale;
    const hglow_k = 0.20 * (config.base_ground_h / c.ground_h);
    const inv_gnd_h = 1.0 / c.ground_h;
    const inv_ws2 = 1.0 / (c.w_scale * c.w_scale);
    const rip_amp = 7.0 * c.w_scale;
    const ocean_t = c.t * 2.4;

    var y = c.horizon + 1;
    while (y < c.h) : (y += 1) {
        const dy: f32 = @floatFromInt(y - c.horizon);
        const norm_y = dy * inv_gnd_h;
        const inv_y = 1.0 - norm_y;
        const depth = depth_k / dy;
        const fog = math.depthFog(depth * c.w_scale);
        const hglow = 1.0 / (1.0 + dy * hglow_k);

        const road_cx = c.roadCenterX(inv_y);

        const gz = depth + travel;
        const cz = math.floorI(gz);
        const fz = gz - @as(f32, @floatFromInt(cz));
        const z_line = fz < 0.08 or fz > 0.92;
        const band = (math.floorI(gz * 0.65) & 1) != 0;

        // Cross-street coordinates synchronized with drawUrbanBlocks().
        const block_f = (gz - 0.55) * (1.0 / config.block_spacing);
        const block_row = math.floorI(block_f);
        const block_frac = block_f - @as(f32, @floatFromInt(block_row));
        const dist_mod = math.remEuclid(block_row + 1, 6);
        const is_cross_major = (dist_mod == 0) and block_frac > 0.36 and block_frac < 0.72;
        const is_cross_minor = !is_cross_major and ((block_row & 1) == 0) and block_frac > 0.45 and block_frac < 0.63;
        const is_cross_road = is_cross_major or is_cross_minor;
        const is_cross_mark = is_cross_major and block_frac > 0.52 and block_frac < 0.56;

        const road = if (band)
            c.sceneMixColor(.{ .r = 10.0, .g = 24.0, .b = 44.0 }, .{ .r = 24.0, .g = 20.0, .b = 38.0 }, .{ .r = 26.0, .g = 42.0, .b = 64.0 })
        else
            c.sceneMixColor(.{ .r = 8.0, .g = 20.0, .b = 38.0 }, .{ .r = 20.0, .g = 17.0, .b = 33.0 }, .{ .r = 22.0, .g = 36.0, .b = 56.0 });

        const st = if (band)
            c.sceneMixColor(.{ .r = 7.0, .g = 18.0, .b = 35.0 }, .{ .r = 20.0, .g = 16.0, .b = 32.0 }, .{ .r = 24.0, .g = 40.0, .b = 62.0 })
        else
            c.sceneMixColor(.{ .r = 5.0, .g = 15.0, .b = 30.0 }, .{ .r = 17.0, .g = 13.0, .b = 28.0 }, .{ .r = 20.0, .g = 35.0, .b = 54.0 });

        const sw = if (band)
            c.sceneMixColor(.{ .r = 16.0, .g = 36.0, .b = 58.0 }, .{ .r = 44.0, .g = 30.0, .b = 48.0 }, .{ .r = 68.0, .g = 98.0, .b = 128.0 })
        else
            c.sceneMixColor(.{ .r = 13.0, .g = 30.0, .b = 50.0 }, .{ .r = 38.0, .g = 25.0, .b = 42.0 }, .{ .r = 58.0, .g = 86.0, .b = 114.0 });

        const lot = if (band)
            c.sceneMixColor(.{ .r = 11.0, .g = 28.0, .b = 46.0 }, .{ .r = 36.0, .g = 26.0, .b = 42.0 }, .{ .r = 88.0, .g = 124.0, .b = 156.0 })
        else
            c.sceneMixColor(.{ .r = 9.0, .g = 23.0, .b = 40.0 }, .{ .r = 30.0, .g = 21.0, .b = 35.0 }, .{ .r = 76.0, .g = 108.0, .b = 140.0 });

        const edge = edge_tint.scale(fog);
        const dash = dash_tint.scale(fog);
        const curb = dash.scale(0.25);
        const lane = dash.scale(0.42);
        const cyb: color.ColorF = .{ .r = 20.0 * fog, .g = 165.0 * fog, .b = 225.0 * fog };

        const wave_row: f32 = if (has_coast) math.fastSin(depth * 2.4 - c.t * 2.2) else 0.0;
        const foam = 0.6 + 0.4 * wave_row;
        const foam_col: color.ColorF = .{
            .r = 65.0 + foam * 55.0,
            .g = 75.0 + foam * 65.0,
            .b = 95.0 + foam * 65.0,
        };
        const ocean_phase = depth * 2.1 - ocean_t;

        const hg_add = hg_pal.scale(hglow).toRgb();

        const sun_spec_k = (0.0022 + norm_y * 0.004) * inv_ws2;
        const wx_step = depth * config.ground_x_scale;
        var wx = -road_cx * wx_step + sway;

        const scan = color.scanFactor(y);
        // Comptime-derived Bayer half-matrix row (zero per-scanline recomputation).
        const bh = &color.bayer_half[@intCast(y & 3)];

        const row = fb.row(y);
        for (row, 0..) |*px, xu| {
            const x: i32 = @intCast(xu);
            const awx = math.absF(wx);
            var s: color.ColorF = .{};

            if (awx < 1.15) {
                s = road;
                if (awx > 1.02) {
                    s.addAssign(edge);
                } else if (awx < 0.055 and band) {
                    s.addAssign(dash);
                }
            } else {
                if (awx < 1.38) {
                    s = sw;
                    if (awx < 1.20) {
                        s.addAssign(curb);
                    }
                } else {
                    const is_par_road = awx < 1.60 or
                        (awx > 2.52 and awx < 2.82) or
                        (awx > 4.28 and awx < 4.62);
                    if (is_par_road or is_cross_road) {
                        s = st;
                        const par_dash = band and
                            ((awx > 2.64 and awx < 2.70) or (awx > 4.42 and awx < 4.48));
                        const cross_dash = is_cross_mark and !is_par_road and
                            ((@as(i32, @intFromFloat(awx * 3.0)) & 1) == 0);
                        if (par_dash or cross_dash) {
                            s.addAssign(lane);
                        }
                    } else {
                        s = lot;
                    }
                }

                // On Sunset Coast right side, blend smoothly into shoreline foam & ocean.
                if (has_coast and wx > 0.0) {
                    const cs: color.ColorF = if (wx < 1.38) foam_col else blk: {
                        const rip = math.fastSin(wx * 1.9 + ocean_phase);
                        const sun_dx = (@as(f32, @floatFromInt(x)) - c.sun_x) + rip * rip_amp;
                        const sun_spec = 1.0 / (1.0 + sun_dx * sun_dx * sun_spec_k);
                        const sparkle: f32 = if (rip > 0.35) (rip - 0.35) * 1.4 else 0.0;
                        const rip_norm = rip * 0.5 + 0.5;
                        break :blk .{
                            .r = 10.0 + sun_spec * (165.0 + sparkle * 65.0),
                            .g = 22.0 + sun_spec * (85.0 + sparkle * 50.0) + rip_norm * 8.0,
                            .b = 54.0 + sun_spec * 45.0 + rip_norm * 18.0,
                        };
                    };
                    s = color.lerpColor(s, cs, c.weights.coast);
                }
            }

            const b: color.Rgb = if (blend_cyber) blk: {
                const cx = math.floorI(wx);
                const fx = wx - @as(f32, @floatFromInt(cx));
                const x_line = fx < 0.075 or fx > 0.925;
                const checker = ((cx +% cz) & 1) != 0;

                var cr: color.ColorF = if (checker)
                    .{ .r = 3.0, .g = 18.0, .b = 46.0 }
                else
                    .{ .r = 1.0, .g = 11.0, .b = 30.0 };
                if (x_line or z_line) {
                    cr.addAssign(cyb);
                }
                break :blk color.lerpColor(cr, s, c.world_vis).toRgb().add(hg_add);
            } else s.toRgb().add(hg_add);

            px.* = color.Abgr.fromScannedRgbVal(b.addScalar(bh[xu & 3]), scan).toU32();
            wx += wx_step;
        }
    }
}
