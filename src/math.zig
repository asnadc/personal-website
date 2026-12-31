//! Freestanding comptime/runtime math primitives matching the bit-exact
//! engine without libm.
//! Tiny 1-2 opcode helpers stay `inline`; multi-opcode pure-scalar helpers
//! (`wrapF`, `smoothstep`, `fastSin`, `hashU32`, `hashF`, `depthFog`) stay
//! normal `fn` so LLVM -Oz (.small) outlines them into minimal Wasm bytecode.

const std = @import("std");
const config = @import("config.zig");

pub inline fn isNan(x: f32) bool {
    return (@as(u32, @bitCast(x)) & 0x7FFF_FFFF) > 0x7F80_0000;
}

pub inline fn isFinite(x: f32) bool {
    return (@as(u32, @bitCast(x)) & 0x7F80_0000) != 0x7F80_0000;
}

pub inline fn absF(x: f32) f32 {
    return @abs(x);
}

pub inline fn absI(x: i32) i32 {
    return if (x < 0) -x else x;
}

pub inline fn minI(a: i32, b: i32) i32 {
    return @min(a, b);
}

pub inline fn maxI(a: i32, b: i32) i32 {
    return @max(a, b);
}

/// Preserves exact `a < b ? a : b` NaN/signed-zero semantics.
pub inline fn minF(a: f32, b: f32) f32 {
    return if (a < b) a else b;
}

/// Preserves exact `a > b ? a : b` NaN/signed-zero semantics.
pub inline fn maxF(a: f32, b: f32) f32 {
    return if (a > b) a else b;
}

/// Native Wasm MVP `f32.floor` (1-byte opcode) + saturating truncation.
pub inline fn floorI(x: f32) i32 {
    return @intFromFloat(@floor(x));
}

pub inline fn roundI(x: f32) i32 {
    return @intFromFloat(@floor(x + 0.5));
}

pub inline fn clampI(x: i32, lo: i32, hi: i32) i32 {
    std.debug.assert(lo <= hi);
    return if (x < lo) lo else if (x > hi) hi else x;
}

pub inline fn clampF(x: f32, lo: f32, hi: f32) f32 {
    std.debug.assert(lo <= hi);
    return if (x < lo) lo else if (x > hi) hi else x;
}

pub inline fn lerpF(a: f32, b: f32, t: f32) f32 {
    return a + (b - a) * t;
}

pub fn wrapF(x: f32, period: f32) f32 {
    std.debug.assert(period > 0.0);
    return x - period * @floor(x / period);
}

pub fn smoothstep(edge0: f32, edge1: f32, x: f32) f32 {
    std.debug.assert(edge1 > edge0);
    const u = clampF((x - edge0) / (edge1 - edge0), 0.0, 1.0);
    return u * u * (3.0 - 2.0 * u);
}

/// Native IEEE-754 f32.sqrt at both comptime and runtime (1-byte Wasm MVP opcode).
pub inline fn sqrtF(x: f32) f32 {
    if (x <= 0.0 or isNan(x)) return 0.0;
    return @sqrt(x);
}

/// Fast parabolic sine approximation with range reduction to [-pi, pi].
pub fn fastSin(x_in: f32) f32 {
    const inv_two_pi: f32 = 0.15915494;
    const half: f32 = if (x_in >= 0.0) 0.5 else -0.5;
    const k: i32 = @intFromFloat(x_in * inv_two_pi + half);
    const x = x_in - config.tau * @as(f32, @floatFromInt(k));
    const ax = @abs(x);
    const y = (1.2732395 * x) - (0.40528473 * x * ax);
    const ay = @abs(y);
    return 0.225 * (y * ay - y) + y;
}

pub fn hashU32(x_in: u32) u32 {
    var x = x_in;
    x ^= x >> 16;
    x *%= 0x7FEB_352D;
    x ^= x >> 15;
    x *%= 0x846C_A68B;
    x ^= x >> 16;
    return x;
}

pub fn hashF(seed: u32) f32 {
    return @as(f32, @floatFromInt(hashU32(seed) & 0xFFFF)) / 65535.0;
}

pub fn depthFog(depth: f32) f32 {
    return 1.0 / (1.0 + depth * depth * 0.015);
}

/// Euclidean remainder for positive divisor.
pub inline fn remEuclid(a: i32, m: i32) i32 {
    std.debug.assert(m > 0);
    return @mod(a, m);
}
