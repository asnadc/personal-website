//! Little-endian ABGR pixel packing (Canvas ImageData), single-source 4x4 Bayer
//! dithering tables (with comptime-derived half table), CRT scanline attenuation,
//! and strongly-typed RGB values.
//! Multi-field struct helpers (`ColorF`, `Rgb`, `Rgb8`, `lerpColor`) stay `inline`
//! to prevent `.rodata` literal spills and Wasm shadow-stack traffic.

const std = @import("std");
const math = @import("math.zig");

/// Single authoritative 4x4 Bayer matrix.
pub const bayer: [4][4]i8 = .{
    .{ -8, 0, -6, 2 },
    .{ 4, -4, 6, -2 },
    .{ -5, 3, -7, 1 },
    .{ 7, -1, 5, -3 },
};

/// Comptime-derived floor(bayer / 2) table used by ground dithering.
pub const bayer_half: [4][4]i8 = blk: {
    var out: [4][4]i8 = undefined;
    for (0..4) |row_idx| {
        for (0..4) |col_idx| {
            out[row_idx][col_idx] = @intCast(((@as(i32, bayer[row_idx][col_idx]) + 8) >> 1) - 4);
        }
    }
    break :blk out;
};

pub inline fn clamp255(v: i32) u8 {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return @intCast(v);
}

/// Scale channel by scanline factor (7 on odd rows, 8 on even rows) without
/// shifting negative values.
pub inline fn applyScan(v: i32, scan: i32) i32 {
    std.debug.assert(scan == 7 or scan == 8);
    return if (v <= 0) 0 else (v * scan) >> 3;
}

/// Scanline multiplier for row y: 7/8 (~87.5%) on odd lines, 8/8 on even.
pub inline fn scanFactor(y: i32) i32 {
    return if ((y & 1) != 0) 7 else 8;
}

/// Compact 3-byte RGB triple for .rodata palettes.
pub const Rgb8 = struct {
    r: u8 = 0,
    g: u8 = 0,
    b: u8 = 0,

    pub inline fn toF(self: Rgb8) ColorF {
        return .{
            .r = @floatFromInt(self.r),
            .g = @floatFromInt(self.g),
            .b = @floatFromInt(self.b),
        };
    }

    pub inline fn toRgb(self: Rgb8) Rgb {
        return .{ .r = self.r, .g = self.g, .b = self.b };
    }

    pub inline fn eql(self: Rgb8, other: Rgb8) bool {
        return self.r == other.r and self.g == other.g and self.b == other.b;
    }
};

comptime {
    if (@sizeOf(Rgb8) != 3) @compileError("Rgb8 must remain 3 bytes for compact .rodata");
}

/// Signed integer RGB triple for shading & scanline composition.
pub const Rgb = struct {
    r: i32 = 0,
    g: i32 = 0,
    b: i32 = 0,

    pub inline fn toF(self: Rgb) ColorF {
        return .{
            .r = @floatFromInt(self.r),
            .g = @floatFromInt(self.g),
            .b = @floatFromInt(self.b),
        };
    }

    pub inline fn addScalar(self: Rgb, d: i32) Rgb {
        return .{ .r = self.r + d, .g = self.g + d, .b = self.b + d };
    }

    pub inline fn add(self: Rgb, other: Rgb) Rgb {
        return .{ .r = self.r + other.r, .g = self.g + other.g, .b = self.b + other.b };
    }

    pub inline fn addAssign(self: *Rgb, other: Rgb) void {
        self.r += other.r;
        self.g += other.g;
        self.b += other.b;
    }

    pub inline fn eql(self: Rgb, other: Rgb) bool {
        return self.r == other.r and self.g == other.g and self.b == other.b;
    }
};

/// Floating-point RGB triple for linear fog & biome blending (bit-exact per channel).
pub const ColorF = struct {
    r: f32 = 0.0,
    g: f32 = 0.0,
    b: f32 = 0.0,

    pub inline fn toRgb(self: ColorF) Rgb {
        return .{
            .r = @intFromFloat(self.r),
            .g = @intFromFloat(self.g),
            .b = @intFromFloat(self.b),
        };
    }

    pub inline fn scale(self: ColorF, s: f32) ColorF {
        return .{ .r = self.r * s, .g = self.g * s, .b = self.b * s };
    }

    pub inline fn add(self: ColorF, other: ColorF) ColorF {
        return .{ .r = self.r + other.r, .g = self.g + other.g, .b = self.b + other.b };
    }

    pub inline fn addAssign(self: *ColorF, other: ColorF) void {
        self.r += other.r;
        self.g += other.g;
        self.b += other.b;
    }
};

pub inline fn lerpColor(a: ColorF, b: ColorF, t: f32) ColorF {
    return .{
        .r = math.lerpF(a.r, b.r, t),
        .g = math.lerpF(a.g, b.g, t),
        .b = math.lerpF(a.b, b.b, t),
    };
}

/// Bit-packed 32-bit little-endian ABGR pixel (0xFFBBGGRR), using Zig 0.18
/// `bitpack struct(u32)` and `@backingInt` / `@fromBackingInt` conversions.
pub const Abgr = bitpack struct(u32) {
    r: u8 = 0,
    g: u8 = 0,
    b: u8 = 0,
    a: u8 = 0xFF,

    pub inline fn fromU32(raw: u32) Abgr {
        return @fromBackingInt(raw);
    }

    pub inline fn toU32(self: Abgr) u32 {
        return @backingInt(self);
    }

    pub fn fromRgb(r: i32, g: i32, b: i32) Abgr {
        return .{
            .r = clamp255(r),
            .g = clamp255(g),
            .b = clamp255(b),
            .a = 0xFF,
        };
    }

    pub inline fn fromRgbVal(c: Rgb) Abgr {
        return fromRgb(c.r, c.g, c.b);
    }

    pub fn fromScannedRgb(r: i32, g: i32, b: i32, scan: i32) Abgr {
        return fromRgb(applyScan(r, scan), applyScan(g, scan), applyScan(b, scan));
    }

    pub inline fn fromScannedRgbVal(c: Rgb, scan: i32) Abgr {
        return fromScannedRgb(c.r, c.g, c.b, scan);
    }

    pub fn blendAdd(self: Abgr, ar: i32, ag: i32, ab: i32) Abgr {
        return fromRgb(
            @as(i32, self.r) + ar,
            @as(i32, self.g) + ag,
            @as(i32, self.b) + ab,
        );
    }

    pub inline fn blendAddVal(self: Abgr, delta: Rgb) Abgr {
        return self.blendAdd(delta.r, delta.g, delta.b);
    }

    pub fn blendAlpha(self: Abgr, sr: i32, sg: i32, sb: i32, a_in: f32) Abgr {
        const a: f32 = if (a_in > 1.0) 1.0 else a_in;
        const dr: i32 = self.r;
        const dg: i32 = self.g;
        const db: i32 = self.b;
        const r: i32 = @intFromFloat(@as(f32, @floatFromInt(dr)) + @as(f32, @floatFromInt(sr - dr)) * a);
        const g: i32 = @intFromFloat(@as(f32, @floatFromInt(dg)) + @as(f32, @floatFromInt(sg - dg)) * a);
        const b: i32 = @intFromFloat(@as(f32, @floatFromInt(db)) + @as(f32, @floatFromInt(sb - db)) * a);
        return fromRgb(r, g, b);
    }

    pub inline fn blendAlphaVal(self: Abgr, src: Rgb, a: f32) Abgr {
        return self.blendAlpha(src.r, src.g, src.b, a);
    }

    pub inline fn eql(self: Abgr, other: Abgr) bool {
        return self.toU32() == other.toU32();
    }
};

comptime {
    if (@sizeOf(Abgr) != @sizeOf(u32)) @compileError("Abgr must be a 32-bit value type");
}
