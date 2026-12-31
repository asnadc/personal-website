//! Layer 9: procedural multi-tier futuristic urbanism with 5 kitbashed
//! architectural archetypes, building-local facade detailing, contact AO,
//! rooftop tech crowns, and inter-tier elevated skybridges.
//! Uses compact descriptor structs + inline zero-spill forwarding wrappers and
//! strongly-typed u8 enums introspectable at comptime.

const color = @import("../color.zig");
const config = @import("../config.zig");
const fb_mod = @import("../fb.zig");
const math = @import("../math.zig");
const scene = @import("../scene.zig");

pub const BiomeKind = enum(u8) {
    valley,
    coast,
    alpine,
};

pub const DistrictZone = enum(u8) {
    downtown,
    civic_campus,
    industrial,
};

pub const Archetype = enum(u8) {
    stepped_skyscraper,
    tapered_arcology,
    cantilever_tower,
    dome_pavilion,
    twin_shaft_complex,
};

pub const FacadeStyle = enum(u8) {
    ribbon,
    vertical_fins,
    asymmetric_cells,
    upper_gallery,
};

/// Compact 16-byte architectural material palette in .rodata.
pub const ArchPalette = struct {
    front: color.Rgb8,
    side: color.Rgb8,
    roof: color.Rgb8,
    win: color.Rgb8,
    alt: color.Rgb8,
    snow_cap: bool,
};

comptime {
    if (@sizeOf(ArchPalette) != 16) @compileError("ArchPalette must stay 16 bytes in .rodata");
}

inline fn zoneFromRem3(v: u32) DistrictZone {
    return switch (v) {
        0 => .downtown,
        1 => .civic_campus,
        else => .industrial,
    };
}

inline fn archetypeFromRem5(v: u32) Archetype {
    return switch (v) {
        0 => .stepped_skyscraper,
        1 => .tapered_arcology,
        2 => .cantilever_tower,
        3 => .dome_pavilion,
        else => .twin_shaft_complex,
    };
}

inline fn facadeFromBits(v: u32) FacadeStyle {
    return switch (v & 3) {
        0 => .ribbon,
        1 => .vertical_fins,
        2 => .asymmetric_cells,
        else => .upper_gallery,
    };
}

/// Contiguous palette table indexed directly by `@backingInt(BiomeKind)`
/// (power-of-2 stride 16 B -> zero pointer switch table in .rodata).
const palettes = [3]ArchPalette{
    // .valley (0)
    .{
        .front = .{ .r = 11, .g = 22, .b = 44 },
        .side = .{ .r = 19, .g = 38, .b = 68 },
        .roof = .{ .r = 58, .g = 152, .b = 198 },
        .win = .{ .r = 72, .g = 218, .b = 248 },
        .alt = .{ .r = 235, .g = 182, .b = 112 },
        .snow_cap = false,
    },
    // .coast (1)
    .{
        .front = .{ .r = 24, .g = 16, .b = 38 },
        .side = .{ .r = 42, .g = 24, .b = 50 },
        .roof = .{ .r = 155, .g = 76, .b = 94 },
        .win = .{ .r = 248, .g = 162, .b = 96 },
        .alt = .{ .r = 245, .g = 108, .b = 148 },
        .snow_cap = false,
    },
    // .alpine (2)
    .{
        .front = .{ .r = 16, .g = 32, .b = 54 },
        .side = .{ .r = 28, .g = 52, .b = 78 },
        .roof = .{ .r = 96, .g = 174, .b = 208 },
        .win = .{ .r = 108, .g = 238, .b = 222 },
        .alt = .{ .r = 175, .g = 228, .b = 255 },
        .snow_cap = true,
    },
};

const TierSlot = struct {
    sx: i32 = 0,
    hw: i32 = 0,
    bh: i32 = 0,
    archetype: Archetype = .stepped_skyscraper,
    active: bool = false,
    fog: f32 = 0.0,
    seed: u32 = 0,
};

const PrismDesc = struct {
    cx: i32,
    base_y: i32,
    bot_hw: i32,
    top_hw: i32,
    height: i32,
    side: i32,
    fog: f32,
    seed: u32,
    facade: FacadeStyle,
    num_floors: i32,
    roof_slant: i32,
};

const DomeDesc = struct {
    cx: i32,
    base_y: i32,
    rx: i32,
    ry: i32,
    side: i32,
    fog: f32,
};

const SkybridgeDesc = struct {
    x_a: i32,
    x_b: i32,
    y_mid: i32,
    height: i32,
    fog: f32,
};

const CrownDesc = struct {
    cx: i32,
    top_y: i32,
    hw: i32,
    spire_h: i32,
    fog: f32,
    seed: u32,
};

const RowSideCtx = struct {
    row_id: i32,
    sy: i32,
    br_h: i32,
    road_cx: f32,
    px_per_u: f32,
    fog: f32,
    biome: BiomeKind,
    side: i32,
    zone: DistrictZone,
};

const SideSplit = struct {
    cur_w: i32,
    side_w: i32,
    split_x: i32,
};

inline fn computeSideSplit(x0: i32, x1: i32, side: i32) SideSplit {
    const cur_w = x1 - x0;
    var side_w = @divTrunc(cur_w * 2, 9);
    if (side_w < 1 and cur_w >= 4) {
        side_w = 1;
    }
    const split_x = if (side < 0) x1 - side_w else x0 + side_w;
    return .{ .cur_w = cur_w, .side_w = side_w, .split_x = split_x };
}

fn drawContactAo(fb: *fb_mod.Framebuffer, cx: i32, base_y: i32, half_w: i32, fog: f32) void {
    if (half_w < 1 or base_y < 0 or base_y >= fb.height()) return;
    var x0 = cx - half_w - 1;
    var x1 = cx + half_w + 1;
    if (x1 < 0 or x0 >= fb.width()) return;
    x0 = math.maxI(x0, 0);
    x1 = math.minI(x1, fb.width() - 1);

    const a0 = 0.34 * fog;
    const a1 = 0.18 * fog;
    const has_next = (base_y + 1) < fb.height();
    var x = x0;
    while (x <= x1) : (x += 1) {
        fb.blendAlpha(x, base_y, 0, 4, 12, a0);
        if (has_next) {
            fb.blendAlpha(x, base_y + 1, 0, 4, 12, a1);
        }
    }
}

/// Taperable 2-face 3D prism with 4 building-local facade styles.
fn drawPrismImpl(
    c: *const scene.FrameCtx,
    fb: *fb_mod.Framebuffer,
    p: *const ArchPalette,
    cx: i32,
    base_y: i32,
    raw_bot_hw: i32,
    raw_top_hw: i32,
    height: i32,
    side: i32,
    fog: f32,
    seed: u32,
    facade: FacadeStyle,
    num_floors: i32,
    roof_slant: i32,
) void {
    if (height < 2) return;
    const bot_hw = math.maxI(raw_bot_hw, 1);
    const top_hw = math.maxI(raw_top_hw, 1);
    const max_hw = math.maxI(bot_hw, top_hw);
    const y0 = base_y - height;
    if (cx + max_hw < 0 or cx - max_hw >= fb.width() or base_y < 0 or y0 >= fb.height()) return;

    const fog_c = c.fog.toF();
    const f_col = color.lerpColor(fog_c, p.front.toF(), fog).toRgb();
    const s_col = color.lerpColor(fog_c, p.side.toF(), fog).toRgb();
    const r_col = color.lerpColor(fog_c, p.roof.toF(), fog).toRgb();
    const use_alt = ((seed >> 9) & 3) == 0;
    const w_col = color.lerpColor(fog_c, (if (use_alt) p.alt else p.win).toF(), fog).toRgb();
    const sn_col = color.lerpColor(fog_c, .{ .r = 188.0, .g = 224.0, .b = 244.0 }, fog).toRgb();

    const slant_h: i32 = if (roof_slant != 0 and height >= 8 and top_hw >= 3)
        math.minI(@divTrunc(height, 5), 6)
    else
        0;

    const has_side_band = (height >= 18) and (max_hw >= 5) and (((seed >> 13) & 3) == 0);
    const sb_y0 = slant_h + @divTrunc(height, 6);
    const sb_y1 = @divTrunc(height * 5, 6);

    const y_start = math.maxI(y0, 0);
    const y_end = math.minI(base_y, fb.height() - 1);

    var y = y_start;
    while (y <= y_end) : (y += 1) {
        const dy = y - y0;
        const hw = math.maxI(top_hw + @divTrunc((bot_hw - top_hw) * dy, height), 1);

        var x0 = cx - hw;
        var x1 = cx + hw;

        if (slant_h > 0 and dy < slant_h) {
            const trim = @divTrunc((slant_h - dy) * hw, slant_h + 1);
            if (roof_slant > 0) {
                x0 += trim;
            } else {
                x1 -= trim;
            }
            if (x0 > x1) continue;
        }

        if (dy == 0) {
            fb.drawHlineRgb(x0, x1, y, if (p.snow_cap) sn_col else r_col);
            continue;
        }

        const sp = computeSideSplit(x0, x1, side);

        if (side < 0) {
            fb.drawHlineRgb(x0, sp.split_x, y, f_col);
            if (sp.split_x < x1) {
                fb.drawHlineRgb(sp.split_x + 1, x1, y, s_col);
            }
        } else {
            if (x0 < sp.split_x) {
                fb.drawHlineRgb(x0, sp.split_x - 1, y, s_col);
            }
            fb.drawHlineRgb(sp.split_x, x1, y, f_col);
        }

        if (slant_h > 0 and dy < slant_h) {
            const ex = if (roof_slant > 0) x0 else x1;
            fb.putPxRgb(ex, y, if (p.snow_cap) sn_col else r_col);
        }

        if (sp.cur_w >= 5) {
            fb.putPxRgb(sp.split_x, y, r_col);
        }

        if (has_side_band and sp.side_w >= 2 and dy >= sb_y0 and dy <= sb_y1) {
            const bx = if (side < 0)
                sp.split_x + 1 + @divTrunc(sp.side_w, 2)
            else
                sp.split_x - 1 - @divTrunc(sp.side_w, 2);
            fb.putPxRgb(bx, y, w_col);
        }

        if (facade == .vertical_fins and sp.cur_w >= 5 and dy >= slant_h + 2 and dy <= height - 2) {
            const fx0 = if (side < 0) x0 + 1 else sp.split_x + 1;
            const fx1 = if (side < 0) sp.split_x - 1 else x1 - 1;
            const fw = fx1 - fx0;
            if (fw >= 2) {
                fb.putPxRgb(fx0 + @divTrunc(fw, 2), y, w_col);
                if (fw >= 8) {
                    fb.putPxRgb(fx0 + @divTrunc(fw, 4), y, w_col);
                    fb.putPxRgb(fx0 + @divTrunc(fw * 3, 4), y, w_col);
                }
            }
        }
    }

    // Building-local horizontal floor details (locked to facade).
    if (facade != .vertical_fins and num_floors > 1 and height >= 8 and max_hw >= 2) {
        const end_f: i32 = if (facade == .upper_gallery) 2 else num_floors;

        var f: i32 = 1;
        while (f < end_f) : (f += 1) {
            const fh = math.hashU32(seed ^ @as(u32, @intCast(f * 31)));
            if (facade != .upper_gallery and (fh & 3) == 0) continue;

            const wy = y0 + @divTrunc(f * height, num_floors);
            if (wy <= y0 + slant_h + 1 or wy >= base_y - 1) continue;

            const dy = wy - y0;
            const hw = top_hw + @divTrunc((bot_hw - top_hw) * dy, height);
            if (hw < 2) continue;

            const x0 = cx - hw;
            const x1 = cx + hw;
            const sp = computeSideSplit(x0, x1, side);

            const fx0 = if (side < 0) x0 + 2 else sp.split_x + 2;
            const fx1 = if (side < 0) sp.split_x - 2 else x1 - 2;
            const fw = fx1 - fx0 + 1;
            if (fw < 2) continue;

            if (facade == .ribbon or facade == .upper_gallery) {
                fb.drawHlineRgb(fx0, fx1, wy, w_col);
                if (fw >= 7 and facade == .ribbon) {
                    fb.putPxRgb(fx0 + @divTrunc(fw, 2), wy, f_col);
                }
            } else {
                const cols: i32 = if (fw >= 10) 4 else if (fw >= 5) 3 else 2;
                var col: i32 = 0;
                while (col < cols) : (col += 1) {
                    if (((fh >> @as(u5, @intCast(col + 2))) & 3) == 0) continue;
                    const wx0 = fx0 + @divTrunc(col * fw, cols);
                    const wx1 = math.maxI(fx0 + @divTrunc((col + 1) * fw, cols) - 2, wx0);
                    fb.drawHlineRgb(wx0, wx1, wy, w_col);
                }
            }
        }
    }
}

inline fn drawPrism(c: *const scene.FrameCtx, fb: *fb_mod.Framebuffer, p: *const ArchPalette, d: PrismDesc) void {
    drawPrismImpl(
        c,
        fb,
        p,
        d.cx,
        d.base_y,
        d.bot_hw,
        d.top_hw,
        d.height,
        d.side,
        d.fog,
        d.seed,
        d.facade,
        d.num_floors,
        d.roof_slant,
    );
}

fn drawDomeImpl(
    c: *const scene.FrameCtx,
    fb: *fb_mod.Framebuffer,
    p: *const ArchPalette,
    cx: i32,
    base_y: i32,
    rx: i32,
    ry: i32,
    side: i32,
    fog: f32,
) void {
    if (rx < 2 or ry < 2) return;
    if (cx + rx < 0 or cx - rx >= fb.width() or base_y < 0 or base_y - ry >= fb.height()) return;

    const inv_rx2 = 1.0 / @as(f32, @floatFromInt(rx * rx));
    const inv_ry2 = 1.0 / @as(f32, @floatFromInt(ry * ry));

    const dy_min = if (base_y >= fb.height()) base_y - (fb.height() - 1) else 0;
    const dy_max = math.minI(ry, base_y);
    const dx_min = math.maxI(-rx, -cx);
    const dx_max = math.minI(rx, fb.width() - 1 - cx);

    const fog_c = c.fog.toF();
    const pf = p.front.toF();
    const pr = p.roof.toF();
    const pw_c = p.win.toF();

    var dy = dy_min;
    while (dy <= dy_max) : (dy += 1) {
        const y = base_y - dy;
        const ny = @as(f32, @floatFromInt(dy)) / @as(f32, @floatFromInt(ry));
        const dy2 = @as(f32, @floatFromInt(dy * dy)) * inv_ry2;

        var dx = dx_min;
        while (dx <= dx_max) : (dx += 1) {
            const d2 = @as(f32, @floatFromInt(dx * dx)) * inv_rx2 + dy2;
            if (d2 > 1.0) continue;

            const nx = @as(f32, @floatFromInt(dx)) / @as(f32, @floatFromInt(rx));
            var lit: f32 = if (side < 0) (nx * 0.45 + 0.50) else (-nx * 0.45 + 0.50);
            lit = math.clampF(lit + ny * 0.35, 0.0, 1.0);

            var base = color.lerpColor(pf, pr, lit * 0.72);
            if (dy == 1 or (ry >= 7 and dy == @divTrunc(ry, 2) and (dx & 1) == 0)) {
                base = color.lerpColor(base, pw_c, 0.55);
            } else if (p.snow_cap and ny > 0.72) {
                base = color.lerpColor(base, .{ .r = 188.0, .g = 224.0, .b = 244.0 }, 0.65);
            }

            fb.putPxRgb(cx + dx, y, color.lerpColor(fog_c, base, fog).toRgb());
        }
    }
}

inline fn drawDome(c: *const scene.FrameCtx, fb: *fb_mod.Framebuffer, p: *const ArchPalette, d: DomeDesc) void {
    drawDomeImpl(c, fb, p, d.cx, d.base_y, d.rx, d.ry, d.side, d.fog);
}

fn drawSkybridgeImpl(
    c: *const scene.FrameCtx,
    fb: *fb_mod.Framebuffer,
    p: *const ArchPalette,
    x_a_in: i32,
    x_b_in: i32,
    y_mid: i32,
    height: i32,
    fog: f32,
) void {
    var x_a = x_a_in;
    var x_b = x_b_in;
    if (x_a > x_b) {
        const tmp = x_a;
        x_a = x_b;
        x_b = tmp;
    }
    const span = x_b - x_a;
    if (span < 4 or height < 2) return;
    if (x_b < 0 or x_a >= fb.width()) return;

    const y_top = y_mid - @divTrunc(height, 2);
    const y_bot = y_top + height - 1;
    if (y_bot < 0 or y_top >= fb.height()) return;

    const fog_c = c.fog.toF();
    const top_c = color.lerpColor(
        fog_c,
        if (p.snow_cap) color.ColorF{ .r = 185.0, .g = 222.0, .b = 242.0 } else p.roof.toF(),
        fog,
    ).toRgb();
    const hull_c = color.lerpColor(fog_c, p.front.toF().scale(0.85), fog).toRgb();
    const gls_c = color.lerpColor(fog_c, color.lerpColor(p.side.toF(), p.win.toF(), 0.78), fog).toRgb();

    fb.drawHlineRgb(x_a, x_b, y_top, top_c);
    if (y_bot > y_top) {
        fb.drawHlineRgb(x_a, x_b, y_bot, hull_c);
    }

    const rib_count: i32 = if (span >= 20) 5 else if (span >= 10) 3 else 2;
    var y = y_top + 1;
    while (y < y_bot) : (y += 1) {
        fb.drawHlineRgb(x_a, x_b, y, gls_c);
        var r: i32 = 1;
        while (r < rib_count) : (r += 1) {
            const rx = x_a + @divTrunc(r * span, rib_count);
            fb.putPxRgb(rx, y, hull_c);
        }
    }

    if (y_bot + 1 < fb.height()) {
        const sx0 = math.maxI(x_a, 0);
        const sx1 = math.minI(x_b, fb.width() - 1);
        const sa = 0.22 * fog;
        var x = sx0;
        while (x <= sx1) : (x += 1) {
            fb.blendAlpha(x, y_bot + 1, 0, 4, 12, sa);
        }
    }
}

inline fn drawSkybridge(c: *const scene.FrameCtx, fb: *fb_mod.Framebuffer, p: *const ArchPalette, d: SkybridgeDesc) void {
    drawSkybridgeImpl(c, fb, p, d.x_a, d.x_b, d.y_mid, d.height, d.fog);
}

fn drawCrownImpl(
    c: *const scene.FrameCtx,
    fb: *fb_mod.Framebuffer,
    p: *const ArchPalette,
    cx: i32,
    top_y: i32,
    hw: i32,
    spire_h: i32,
    fog: f32,
    seed: u32,
) void {
    if (spire_h < 2) return;
    const m = color.lerpColor(c.fog.toF(), p.roof.toF().scale(0.85), fog).toRgb();
    const alt_glow = p.alt.toF().scale(0.55).scale(fog).toRgb();

    const kind = (seed >> 11) & 3;
    if (kind == 0 and hw >= 3) {
        const span = @divTrunc(hw, 2);
        var k: i32 = 0;
        while (k < 2) : (k += 1) {
            const sx = cx + (if (k == 0) -span else span);
            const sh = if (k == 1) math.maxI(@divTrunc(spire_h * 3, 4), 2) else math.maxI(spire_h, 2);
            var my: i32 = 1;
            while (my <= sh) : (my += 1) {
                fb.putPxRgb(sx, top_y - my, m);
            }
            fb.blendAddRgb(sx, top_y - sh - 1, alt_glow);
        }
    } else if (kind == 1 and hw >= 3) {
        const dw = if (hw > 6) 5 else hw - 1;
        fb.drawHlineRgb(cx - dw, cx + dw, top_y - 1, m);
        const win_glow = p.win.toF().scale(0.50).scale(fog).toRgb();
        fb.blendAddRgb(cx - dw, top_y - 2, win_glow);
        fb.blendAddRgb(cx + dw, top_y - 2, win_glow);
    } else {
        var my: i32 = 1;
        while (my <= spire_h) : (my += 1) {
            fb.putPxRgb(cx, top_y - my, m);
        }
        if (spire_h >= 5) {
            const cy = top_y - @divTrunc(spire_h * 2, 3);
            fb.drawHlineRgb(cx - 1, cx + 1, cy, m);
        }
        fb.blendAddRgb(cx, top_y - spire_h - 1, alt_glow);
    }
}

inline fn drawCrown(c: *const scene.FrameCtx, fb: *fb_mod.Framebuffer, p: *const ArchPalette, d: CrownDesc) void {
    drawCrownImpl(c, fb, p, d.cx, d.top_y, d.hw, d.spire_h, d.fog, d.seed);
}

fn drawKitbashBuilding(
    c: *const scene.FrameCtx,
    fb: *fb_mod.Framebuffer,
    pal: *const ArchPalette,
    rc: *const RowSideCtx,
    sl: *const TierSlot,
    tier: i32,
) void {
    const sx = sl.sx;
    const hw = sl.hw;
    const bh = sl.bh;
    const sy = rc.sy;
    const side = rc.side;
    const fog = sl.fog;
    const seed = sl.seed;
    const h0 = math.hashU32(seed);
    const facade = facadeFromBits(h0 >> 2);

    drawContactAo(fb, sx, sy, hw, fog);

    switch (sl.archetype) {
        .stepped_skyscraper => {
            const slant: i32 = if (((h0 >> 8) & 3) == 0) side else 0;
            const floors: i32 = if (tier == 0) 4 else if (tier == 1) 7 else 10;
            drawPrism(c, fb, pal, .{
                .cx = sx,
                .base_y = sy,
                .bot_hw = hw,
                .top_hw = hw,
                .height = bh,
                .side = side,
                .fog = fog,
                .seed = seed,
                .facade = facade,
                .num_floors = floors,
                .roof_slant = slant,
            });
            if (bh >= 10 and hw >= 3) {
                const ch = @divTrunc(bh, 4);
                const cw = @divTrunc(hw * 3, 5);
                drawPrism(c, fb, pal, .{
                    .cx = sx,
                    .base_y = sy - bh,
                    .bot_hw = cw,
                    .top_hw = cw,
                    .height = ch,
                    .side = side,
                    .fog = fog,
                    .seed = seed +% 5,
                    .facade = .upper_gallery,
                    .num_floors = 3,
                    .roof_slant = 0,
                });
                if (tier >= 1 and (((h0 >> 10) & 1) != 0)) {
                    drawCrown(c, fb, pal, .{
                        .cx = sx,
                        .top_y = sy - bh - ch,
                        .hw = cw,
                        .spire_h = @divTrunc(ch, 2) + 2,
                        .fog = fog,
                        .seed = seed,
                    });
                }
            }
        },
        .tapered_arcology => {
            const taper: i32 = if (rc.biome == .alpine) 45 else 60;
            const top_hw = math.maxI(@divTrunc(hw * taper, 100), 1);
            const floors: i32 = if (tier == 0) 4 else if (tier == 1) 7 else 9;
            drawPrism(c, fb, pal, .{
                .cx = sx,
                .base_y = sy,
                .bot_hw = hw,
                .top_hw = top_hw,
                .height = bh,
                .side = side,
                .fog = fog,
                .seed = seed,
                .facade = facade,
                .num_floors = floors,
                .roof_slant = 0,
            });
            if (bh >= 12 and top_hw >= 2) {
                const ch = @divTrunc(bh, 6);
                drawPrism(c, fb, pal, .{
                    .cx = sx,
                    .base_y = sy - bh,
                    .bot_hw = top_hw,
                    .top_hw = top_hw,
                    .height = ch,
                    .side = side,
                    .fog = fog,
                    .seed = seed +% 6,
                    .facade = .upper_gallery,
                    .num_floors = 2,
                    .roof_slant = 0,
                });
                drawCrown(c, fb, pal, .{
                    .cx = sx,
                    .top_y = sy - bh - ch,
                    .hw = top_hw,
                    .spire_h = ch + 2,
                    .fog = fog,
                    .seed = seed +% 3,
                });
            }
        },
        .cantilever_tower => {
            const shaft_h = @divTrunc(bh * 3, 5);
            const shaft_w = math.maxI(@divTrunc(hw * 2, 3), 1);
            drawPrism(c, fb, pal, .{
                .cx = sx,
                .base_y = sy,
                .bot_hw = shaft_w,
                .top_hw = shaft_w,
                .height = shaft_h,
                .side = side,
                .fog = fog,
                .seed = seed,
                .facade = .vertical_fins,
                .num_floors = 5,
                .roof_slant = 0,
            });
            const head_h = bh - shaft_h;
            const head_top = math.maxI(@divTrunc(hw * 9, 10), shaft_w);
            drawPrism(c, fb, pal, .{
                .cx = sx,
                .base_y = sy - shaft_h,
                .bot_hw = shaft_w,
                .top_hw = head_top,
                .height = head_h,
                .side = side,
                .fog = fog,
                .seed = seed +% 7,
                .facade = .ribbon,
                .num_floors = 4,
                .roof_slant = side,
            });
            if (tier >= 1 and head_h >= 6) {
                drawCrown(c, fb, pal, .{
                    .cx = sx,
                    .top_y = sy - bh,
                    .hw = head_top,
                    .spire_h = @divTrunc(bh, 7) + 1,
                    .fog = fog,
                    .seed = seed +% 19,
                });
            }
        },
        .dome_pavilion => {
            const pod_h = math.maxI(@divTrunc(bh * 3, 5), 3);
            drawPrism(c, fb, pal, .{
                .cx = sx,
                .base_y = sy,
                .bot_hw = hw,
                .top_hw = @divTrunc(hw * 9, 10),
                .height = pod_h,
                .side = side,
                .fog = fog,
                .seed = seed,
                .facade = .ribbon,
                .num_floors = 4,
                .roof_slant = 0,
            });
            const rx = @divTrunc(hw * 7, 10);
            const ry = math.minI(bh - pod_h, rx + 2);
            if (rx >= 2 and ry >= 2) {
                drawDome(c, fb, pal, .{
                    .cx = sx,
                    .base_y = sy - pod_h,
                    .rx = rx,
                    .ry = ry,
                    .side = side,
                    .fog = fog,
                });
            }
        },
        .twin_shaft_complex => {
            const pod_h = math.maxI(@divTrunc(bh, 3), 3);
            drawPrism(c, fb, pal, .{
                .cx = sx,
                .base_y = sy,
                .bot_hw = hw,
                .top_hw = hw,
                .height = pod_h,
                .side = side,
                .fog = fog,
                .seed = seed,
                .facade = .ribbon,
                .num_floors = 3,
                .roof_slant = 0,
            });
            if (hw >= 3) {
                const tw = math.maxI(@divTrunc(hw * 3, 8), 1);
                const off = hw - tw;
                const h_a = bh - pod_h;
                const h_b = @divTrunc(h_a * 4, 5);
                drawPrism(c, fb, pal, .{
                    .cx = sx - off,
                    .base_y = sy - pod_h,
                    .bot_hw = tw,
                    .top_hw = tw,
                    .height = h_a,
                    .side = side,
                    .fog = fog,
                    .seed = seed +% 11,
                    .facade = facade,
                    .num_floors = 6,
                    .roof_slant = 0,
                });
                drawPrism(c, fb, pal, .{
                    .cx = sx + off,
                    .base_y = sy - pod_h,
                    .bot_hw = tw,
                    .top_hw = tw,
                    .height = h_b,
                    .side = side,
                    .fog = fog,
                    .seed = seed +% 13,
                    .facade = facade,
                    .num_floors = 5,
                    .roof_slant = 0,
                });
                if (h_b >= 8 and off >= 3) {
                    const br_h = math.clampI(@divTrunc(h_b, 8), 2, 4);
                    const br_y = sy - pod_h - @divTrunc(h_b * 3, 5);
                    drawSkybridge(c, fb, pal, .{
                        .x_a = sx - off + tw,
                        .x_b = sx + off - tw,
                        .y_mid = br_y,
                        .height = br_h,
                        .fog = fog,
                    });
                }
                if (tier >= 1 and h_a >= 10) {
                    drawCrown(c, fb, pal, .{
                        .cx = sx - off,
                        .top_y = sy - pod_h - h_a,
                        .hw = tw,
                        .spire_h = @divTrunc(h_a, 5),
                        .fog = fog,
                        .seed = seed +% 23,
                    });
                }
            }
        },
    }
}

fn buildTierSlot(rc: *const RowSideCtx, tier: i32) TierSlot {
    const seed: u32 = @bitCast(rc.row_id *% 29 +% tier *% 7 +% (if (rc.side < 0) @as(i32, 3) else @as(i32, 17)));
    const h0 = math.hashU32(seed);
    const occ = h0 & 7;

    if (tier == 0 or tier == 2) {
        if (rc.zone == .civic_campus and occ < 3) return .{};
        if (rc.zone != .civic_campus and occ < 2) return .{};
    } else {
        if (rc.zone == .downtown and occ == 0) return .{};
        if (rc.zone != .downtown and occ < 2) return .{};
    }

    var archetype = archetypeFromRem5((h0 >> 4) % 5);
    if (rc.zone == .civic_campus and ((h0 & 1) != 0)) {
        archetype = .dome_pavilion;
    }
    if (rc.zone == .industrial and archetype == .dome_pavilion) {
        archetype = .tapered_arcology;
    }
    if (rc.biome == .coast and tier == 0) {
        archetype = .dome_pavilion;
    }
    if (rc.biome == .alpine and archetype == .twin_shaft_complex) {
        archetype = .tapered_arcology;
    }

    var w_u: f32 = 0.0;
    var h_u: f32 = 0.0;
    if (tier == 0) {
        w_u = 0.38 + math.hashF(seed +% 2) * 0.20;
        h_u = (if (rc.zone == .downtown) @as(f32, 0.72) else @as(f32, 0.52)) + math.hashF(seed +% 3) * 0.55;
    } else if (tier == 1) {
        w_u = 0.48 + math.hashF(seed +% 2) * 0.30;
        h_u = (if (rc.zone == .civic_campus) @as(f32, 1.15) else @as(f32, 1.55)) + math.hashF(seed +% 3) * 1.25;
    } else {
        w_u = 0.78 + math.hashF(seed +% 2) * 0.52;
        h_u = (if (rc.zone == .civic_campus) @as(f32, 2.05) else @as(f32, 2.65)) + math.hashF(seed +% 3) * 1.95;
    }
    if (rc.biome == .coast) {
        h_u *= 0.82;
    }

    const hw = math.maxI(@intFromFloat(w_u * rc.px_per_u), 1);
    const bh: i32 = @intFromFloat(h_u * rc.px_per_u);
    if (bh < 3) return .{};

    const lat_min: f32 = if (tier == 0) 1.92 else if (tier == 1) 3.18 else 5.05;
    const lat_rng: f32 = if (tier == 0) 0.28 else if (tier == 1) 0.68 else 1.65;
    const fog_scale: f32 = if (tier == 0) 1.0 else if (tier == 1) 0.89 else 0.74;
    const lateral = lat_min + math.hashF(seed +% 1) * lat_rng;

    return .{
        .sx = @intFromFloat(rc.road_cx + @as(f32, @floatFromInt(rc.side)) * lateral * rc.px_per_u),
        .hw = hw,
        .bh = bh,
        .archetype = archetype,
        .active = true,
        .fog = rc.fog * fog_scale,
        .seed = seed,
    };
}

fn maybeDrawInterTierBridge(
    c: *const scene.FrameCtx,
    fb: *fb_mod.Framebuffer,
    pal: *const ArchPalette,
    rc: *const RowSideCtx,
    outer: *const TierSlot,
    inner: *const TierSlot,
    outer_tier: i32,
) void {
    if (!outer.active or !inner.active or rc.br_h < 2) return;
    const bh_hash = math.hashU32(outer.seed ^ 0x51A7);
    const want_bridge = if (outer_tier == 2)
        ((rc.zone == .downtown or rc.biome == .alpine) and ((bh_hash & 3) == 0))
    else
        ((rc.zone != .civic_campus or rc.biome == .alpine) and ((bh_hash & 1) == 0));
    if (!want_bridge) return;

    const min_h = math.minI(outer.bh, inner.bh);
    if (min_h >= 10) {
        drawSkybridge(c, fb, pal, .{
            .x_a = outer.sx - rc.side * @divTrunc(outer.hw, 4),
            .x_b = inner.sx,
            .y_mid = rc.sy - @divTrunc(min_h * 58, 100),
            .height = rc.br_h,
            .fog = 0.5 * (outer.fog + inner.fog),
        });
    }
}

/// Layer 9: depth-sorted urban blocks locked to their birth-time biome and district.
pub fn drawUrbanBlocks(c: *const scene.FrameCtx, fb: *fb_mod.Framebuffer) void {
    const travel = c.journey_t * config.travel_speed;
    const base_row = math.floorI(travel / config.block_spacing);
    const depth_k = config.depth_base * c.cam_scale;
    const x_k = config.block_x_scale / c.cam_scale;

    var i: i32 = config.num_block_rows - 1;
    while (i >= 0) : (i -= 1) {
        const row_id = base_row + i;
        if (row_id < 7) continue;

        const z = @as(f32, @floatFromInt(row_id)) * config.block_spacing - travel + 0.55;
        if (z < 0.34) continue;

        const dy = depth_k / z;
        const sy = c.horizon + @as(i32, @intFromFloat(dy));
        if (sy <= c.horizon + 1 or sy >= c.h + 44) continue;

        const norm_y = math.clampF(dy / c.ground_h, 0.0, 1.0);
        const road_cx = c.roadCenterX(1.0 - norm_y);
        const px_per_u = dy * x_k;
        const fog = math.depthFog(z * c.w_scale);
        if (fog < 0.025) continue;

        // Lock scene and urban district at row birth time.
        const row_t = @as(f32, @floatFromInt(row_id)) * (config.block_spacing / config.travel_speed);
        const rw = scene.BiomeWeights.at(row_t);

        const biome: BiomeKind = if (rw.coast > 0.50)
            .coast
        else if (rw.alpine > 0.50)
            .alpine
        else
            .valley;
        const pal: *const ArchPalette = &palettes[@backingInt(biome)];

        const district_id = math.floorI(@as(f32, @floatFromInt(row_id)) / 6.0);
        const br_h = math.minI(@intFromFloat(0.16 * px_per_u), 5);

        var side: i32 = -1;
        while (side <= 1) : (side += 2) {
            if (side > 0 and rw.coast > 0.30) continue;

            const dist_h = math.hashU32(@bitCast(
                district_id *% 97 +% (if (side < 0) @as(i32, 13) else @as(i32, 29)),
            ));
            const rc: RowSideCtx = .{
                .row_id = row_id,
                .sy = sy,
                .br_h = br_h,
                .road_cx = road_cx,
                .px_per_u = px_per_u,
                .fog = fog,
                .biome = biome,
                .side = side,
                .zone = zoneFromRem3(dist_h % 3),
            };

            // Precompute all 3 lateral tiers cleanly in a fixed array.
            var slots: [3]TierSlot = undefined;
            for (0..3) |tu| {
                slots[tu] = buildTierSlot(&rc, @intCast(tu));
            }

            // Draw outer-to-inner: tier 2 -> bridge -> tier 1 -> bridge -> tier 0.
            var ti: usize = 3;
            while (ti > 0) {
                ti -= 1;
                const t: i32 = @intCast(ti);
                if (slots[ti].active) {
                    drawKitbashBuilding(c, fb, pal, &rc, &slots[ti], t);
                }
                if (ti > 0) {
                    maybeDrawInterTierBridge(c, fb, pal, &rc, &slots[ti], &slots[ti - 1], t);
                }
            }
        }
    }
}
