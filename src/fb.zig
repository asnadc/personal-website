//! Adaptive static framebuffer with decoupled .bss pixel storage,
//! bounds-checked row/pixel views, and UB-free portrait resize arithmetic.

const std = @import("std");
const color = @import("color.zig");
const config = @import("config.zig");
const math = @import("math.zig");

/// Decoupled static backing store residing entirely in .bss (excluded from the .wasm payload).
pub const FramebufferStorage = struct {
    pixels: [config.max_pixels]u32 align(16) = @splat(0),
};

pub const ResizeResult = struct {
    packed_dims: u32,
    changed: bool,
};

pub const Framebuffer = struct {
    storage: *[config.max_pixels]u32,
    w: i32 = config.base_w,
    h: i32 = config.base_h,
    ready: bool = false,

    pub fn init(storage: *[config.max_pixels]u32) Framebuffer {
        return .{ .storage = storage };
    }

    pub fn width(self: Framebuffer) i32 {
        return self.w;
    }

    pub fn height(self: Framebuffer) i32 {
        return self.h;
    }

    pub fn packedDims(self: Framebuffer) u32 {
        return (@as(u32, @intCast(self.w)) << 16) | @as(u32, @intCast(self.h));
    }

    pub fn dataPtr(self: *Framebuffer) [*]u32 {
        return self.storage;
    }

    pub fn pixels(self: *const Framebuffer) []const u32 {
        const len = @as(usize, @intCast(self.w)) * @as(usize, @intCast(self.h));
        return self.storage[0..len];
    }

    pub fn at(self: *Framebuffer, y: i32, x: i32) *u32 {
        std.debug.assert(x >= 0 and x < self.w and y >= 0 and y < self.h);
        const idx = @as(usize, @intCast(y)) * @as(usize, @intCast(self.w)) + @as(usize, @intCast(x));
        return &self.storage[idx];
    }

    pub fn atConst(self: *const Framebuffer, y: i32, x: i32) u32 {
        std.debug.assert(x >= 0 and x < self.w and y >= 0 and y < self.h);
        const idx = @as(usize, @intCast(y)) * @as(usize, @intCast(self.w)) + @as(usize, @intCast(x));
        return self.storage[idx];
    }

    pub fn row(self: *Framebuffer, y: i32) []u32 {
        std.debug.assert(y >= 0 and y < self.h);
        const stride: usize = @intCast(self.w);
        const start = @as(usize, @intCast(y)) * stride;
        return self.storage[start .. start + stride];
    }

    pub fn clear(self: *Framebuffer) void {
        const len = @as(usize, @intCast(self.w)) * @as(usize, @intCast(self.h));
        @memset(self.storage[0..len], 0);
    }

    /// Portrait-aware resize with mobile chrome hysteresis.
    /// Guards float->int conversion before casting to avoid float-cast-overflow
    /// on extreme aspect ratios (e.g. (1, maxInt(i32))).
    pub fn resize(self: *Framebuffer, vw_in: i32, vh_in: i32) ResizeResult {
        const vw: i32 = if (vw_in < 1) 1 else vw_in;
        const vh: i32 = if (vh_in < 1) 1 else vh_in;

        const aspect: f32 = @as(f32, @floatFromInt(vw)) / @as(f32, @floatFromInt(vh));
        var w: i32 = config.base_w;
        var h: i32 = config.base_h;

        if (aspect < @as(f32, @floatFromInt(config.base_w)) / @as(f32, @floatFromInt(config.base_h))) {
            w = math.clampI(
                math.roundI(math.sqrtF(@as(f32, @floatFromInt(config.base_pixels)) * aspect)),
                128,
                config.max_w,
            );
            const hf: f32 = @as(f32, @floatFromInt(w)) / aspect;
            if (!(hf <= @as(f32, @floatFromInt(config.max_h)))) {
                h = config.max_h;
                const wf: f32 = @as(f32, @floatFromInt(h)) * aspect;
                const min_dim_f: f32 = @floatFromInt(config.min_dim);
                w = if (wf < min_dim_f) config.min_dim else math.clampI(math.roundI(wf), config.min_dim, config.max_w);
            } else {
                h = math.roundI(hf);
                if (h > config.max_h) {
                    h = config.max_h;
                    w = math.clampI(math.roundI(@as(f32, @floatFromInt(h)) * aspect), config.min_dim, config.max_w);
                }
            }
            w &= ~@as(i32, 1);
            h &= ~@as(i32, 1);
        }

        if (w < config.min_dim or h < config.min_dim or w > config.max_w or h > config.max_h or
            (@as(usize, @intCast(w)) * @as(usize, @intCast(h)) > config.max_pixels))
        {
            w = config.base_w;
            h = config.base_h;
        }

        // Absorb small mobile browser chrome height shifts without reallocating canvas.
        if (self.ready and math.absI(w - self.w) <= 8 and math.absI(h - self.h) <= 16) {
            return .{ .packed_dims = self.packedDims(), .changed = false };
        }

        const changed = (w != self.w) or (h != self.h);
        if (changed) {
            self.w = w;
            self.h = h;
        }
        self.ready = true;
        return .{ .packed_dims = self.packedDims(), .changed = changed };
    }

    pub fn putPx(self: *Framebuffer, x: i32, y: i32, r: i32, g: i32, b: i32) void {
        if (x < 0 or x >= self.w or y < 0 or y >= self.h) return;
        self.at(y, x).* = color.Abgr.fromScannedRgb(r, g, b, color.scanFactor(y)).toU32();
    }

    pub inline fn putPxRgb(self: *Framebuffer, x: i32, y: i32, col: color.Rgb) void {
        self.putPx(x, y, col.r, col.g, col.b);
    }

    pub fn blendAdd(self: *Framebuffer, x: i32, y: i32, ar: i32, ag: i32, ab: i32) void {
        if (x < 0 or x >= self.w or y < 0 or y >= self.h) return;
        const slot = self.at(y, x);
        slot.* = color.Abgr.fromU32(slot.*).blendAdd(ar, ag, ab).toU32();
    }

    pub inline fn blendAddRgb(self: *Framebuffer, x: i32, y: i32, delta: color.Rgb) void {
        self.blendAdd(x, y, delta.r, delta.g, delta.b);
    }

    pub fn blendAlpha(self: *Framebuffer, x: i32, y: i32, sr: i32, sg: i32, sb: i32, a: f32) void {
        if (x < 0 or x >= self.w or y < 0 or y >= self.h or !(a > 0.0)) return;
        const slot = self.at(y, x);
        slot.* = color.Abgr.fromU32(slot.*).blendAlpha(sr, sg, sb, a).toU32();
    }

    pub inline fn blendAlphaRgb(self: *Framebuffer, x: i32, y: i32, src: color.Rgb, a: f32) void {
        self.blendAlpha(x, y, src.r, src.g, src.b, a);
    }

    pub fn drawHline(self: *Framebuffer, x0_in: i32, x1_in: i32, y: i32, r: i32, g: i32, b: i32) void {
        if (y < 0 or y >= self.h) return;
        var x0 = x0_in;
        var x1 = x1_in;
        if (x0 > x1) {
            const tmp = x0;
            x0 = x1;
            x1 = tmp;
        }
        if (x1 < 0 or x0 >= self.w) return;
        const xs: usize = @intCast(math.maxI(x0, 0));
        const xe: usize = @intCast(math.minI(x1, self.w - 1));
        const col = color.Abgr.fromScannedRgb(r, g, b, color.scanFactor(y)).toU32();
        const dst = self.row(y);
        for (dst[xs .. xe + 1]) |*px| {
            px.* = col;
        }
    }

    pub inline fn drawHlineRgb(self: *Framebuffer, x0: i32, x1: i32, y: i32, col: color.Rgb) void {
        self.drawHline(x0, x1, y, col.r, col.g, col.b);
    }
};
