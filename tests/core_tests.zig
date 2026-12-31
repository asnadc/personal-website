//! Phase 1 bit-exact verification suite for core modules (config, math, color, fb, input, scene).

const std = @import("std");
const pw = @import("pw");

inline fn fbits(x: f32) u32 {
    return @bitCast(x);
}

/// Zig 0.17+/0.18 SoA reflection auditor: recursively verifies every f32 field is finite.
fn auditFiniteFloats(obj: anytype) !usize {
    const T = @TypeOf(obj);
    const info = @typeInfo(T).@"struct";
    var float_fields: usize = 0;

    inline for (info.field_names, info.field_types) |field_name, FieldT| {
        if (FieldT == f32) {
            const val = @field(obj, field_name);
            if (!pw.math.isFinite(val)) {
                return error.NonFiniteFloatField;
            }
            float_fields += 1;
        } else if (@typeInfo(FieldT) == .@"struct") {
            float_fields += try auditFiniteFloats(@field(obj, field_name));
        }
    }
    return float_fields;
}

// ============================================================================
// 1. Compile-time proofs (zero runtime cost — mirror of v3.0.0 static_asserts)
// ============================================================================
comptime {
    std.debug.assert(fbits(pw.math.fastSin(0.0)) == 0x0000_0000);
    std.debug.assert(fbits(pw.math.fastSin(0.5)) == 0x3EF5_6A9A);
    std.debug.assert(fbits(pw.math.fastSin(pw.config.frac_pi_2)) == 0x3F7F_FFFE);
    std.debug.assert(fbits(pw.math.fastSin(pw.config.pi)) == 0x34C6_6668);
    std.debug.assert(fbits(pw.math.fastSin(-2.3)) == 0xBF3F_17B5);
    std.debug.assert(fbits(pw.math.fastSin(100.0)) == 0xBF01_A343);
    std.debug.assert(fbits(pw.math.fastSin(-1000.5)) == 0xBF7E_CC43);

    std.debug.assert(fbits(pw.math.sqrtF(-1.0)) == 0x0000_0000);
    std.debug.assert(fbits(pw.math.sqrtF(0.25)) == 0x3F00_0000);
    std.debug.assert(fbits(pw.math.sqrtF(2.0)) == 0x3FB5_04F3);
    std.debug.assert(fbits(pw.math.sqrtF(57_600.0)) == 0x4370_0000);
    std.debug.assert(fbits(pw.math.sqrtF(12_345.678)) == 0x42DE_38E3);

    std.debug.assert(pw.math.hashU32(0x0000_0000) == 0x0000_0000);
    std.debug.assert(pw.math.hashU32(0x0000_0001) == 0x6889_90C0);
    std.debug.assert(pw.math.hashU32(0x0000_002A) == 0x1727_33C2);
    std.debug.assert(pw.math.hashU32(0xDEAD_BEEF) == 0xE628_C683);
    std.debug.assert(pw.math.hashU32(0xFFFF_FFFF) == 0x6768_824A);

    std.debug.assert(pw.color.Abgr.fromRgb(0x12, 0x34, 0x56).toU32() == 0xFF56_3412);
    std.debug.assert(pw.color.Abgr.fromRgb(-50, 300, 128).toU32() == 0xFF80_FF00);
    std.debug.assert(pw.color.applyScan(-10, 7) == 0);
    std.debug.assert(pw.color.applyScan(255, 7) == ((255 * 7) >> 3));

    const valley = pw.scene.FrameCtx.make(320, 180, 8.0, 8.0, 0.0, 0.0);
    std.debug.assert(valley.horizon == 104);
    std.debug.assert(fbits(valley.curve) == 0x3FB8_F0FC);
    std.debug.assert(fbits(valley.curve_drift) == 0x3FED_0123);
    std.debug.assert(fbits(valley.sun_x) == 0x4362_BDF5);
    std.debug.assert(valley.fog.eql(.{ .r = 8, .g = 46, .b = 76 }));
}

// ============================================================================
// 2. Runtime unit tests (math, color, framebuffer, input, scene)
// ============================================================================

test "math and color bit-exact primitives" {
    const nan_v = std.math.nan(f32);
    const inf_v = std.math.inf(f32);

    try std.testing.expect(pw.math.isNan(nan_v));
    try std.testing.expect(!pw.math.isFinite(nan_v));
    try std.testing.expect(!pw.math.isFinite(inf_v));
    try std.testing.expect(!pw.math.isFinite(-inf_v));
    try std.testing.expect(pw.math.isFinite(0.0));
    try std.testing.expectEqual(@as(u32, 0x0000_0000), fbits(pw.math.sqrtF(nan_v)));

    try std.testing.expectEqual(@as(i32, 2), pw.math.floorI(2.9));
    try std.testing.expectEqual(@as(i32, -3), pw.math.floorI(-2.1));
    try std.testing.expectEqual(@as(i32, -2), pw.math.floorI(-2.0));
    try std.testing.expectEqual(@as(i32, 3), pw.math.roundI(2.5));
    try std.testing.expectEqual(@as(i32, -3), pw.math.roundI(-2.6));
    try std.testing.expectEqual(@as(i32, 0), pw.math.clampI(-5, 0, 10));
    try std.testing.expectEqual(@as(i32, 10), pw.math.clampI(15, 0, 10));
    try std.testing.expectEqual(@as(i32, 7), pw.math.clampI(7, 0, 10));
    try std.testing.expect(pw.math.absF(pw.math.wrapF(46.5, 45.0) - 1.5) < 1e-6);
    try std.testing.expect(pw.math.absF(pw.math.wrapF(-1.5, 45.0) - 43.5) < 1e-6);
    try std.testing.expectEqual(@as(f32, 0.0), pw.math.smoothstep(10.0, 20.0, 5.0));
    try std.testing.expectEqual(@as(f32, 1.0), pw.math.smoothstep(10.0, 20.0, 25.0));
    try std.testing.expectEqual(@as(f32, 0.5), pw.math.smoothstep(10.0, 20.0, 15.0));
    try std.testing.expectEqual(@as(i32, 5), pw.math.remEuclid(-1, 6));
    try std.testing.expectEqual(@as(i32, 0), pw.math.remEuclid(6, 6));

    const base = pw.color.Abgr.fromRgb(100, 200, 50);
    try std.testing.expect(base.blendAdd(200, 100, -80).eql(pw.color.Abgr.fromRgb(255, 255, 0)));
    try std.testing.expect(base.blendAlpha(200, 100, 150, 0.5).eql(pw.color.Abgr.fromRgb(150, 150, 100)));

    // Cross-check clamp255 against std.math.clamp & comptime bayer_half formula.
    const sat_vals = [_]i32{ -1000, -1, 0, 1, 127, 255, 256, 10_000 };
    for (sat_vals) |v| {
        const expected: u8 = @intCast(std.math.clamp(v, 0, 255));
        try std.testing.expectEqual(expected, pw.color.clamp255(v));
    }
    for (0..4) |r| {
        for (0..4) |c| {
            const expected: i32 = ((@as(i32, pw.color.bayer[r][c]) + 8) >> 1) - 4;
            try std.testing.expectEqual(expected, @as(i32, pw.color.bayer_half[r][c]));
        }
    }
}

test "framebuffer resize, hysteresis, clipping, and blending" {
    const ResizeCase = struct { vw: i32, vh: i32, exp_w: i32, exp_h: i32 };
    const cases = [_]ResizeCase{
        .{ .vw = 1920, .vh = 1080, .exp_w = 320, .exp_h = 180 },
        .{ .vw = 2560, .vh = 1080, .exp_w = 320, .exp_h = 180 },
        .{ .vw = 800, .vh = 800, .exp_w = 240, .exp_h = 240 },
        .{ .vw = 390, .vh = 844, .exp_w = 162, .exp_h = 352 },
        .{ .vw = 200, .vh = 1000, .exp_w = 84, .exp_h = 420 },
        .{ .vw = 1, .vh = 1, .exp_w = 240, .exp_h = 240 },
        .{ .vw = 0, .vh = -5, .exp_w = 240, .exp_h = 240 },
        // Regression: extreme aspect ratios must never trigger float-cast-overflow
        .{ .vw = 1, .vh = std.math.maxInt(i32), .exp_w = 64, .exp_h = 420 },
        .{ .vw = std.math.maxInt(i32), .vh = 1, .exp_w = 320, .exp_h = 180 },
    };

    var storage: pw.fb.FramebufferStorage = .{};
    for (cases) |tc| {
        var f = pw.fb.Framebuffer.init(&storage.pixels);
        const res = f.resize(tc.vw, tc.vh);
        try std.testing.expectEqual(@as(u32, @intCast(tc.exp_w)), res.packed_dims >> 16);
        try std.testing.expectEqual(@as(u32, @intCast(tc.exp_h)), res.packed_dims & 0xFFFF);
        try std.testing.expectEqual(tc.exp_w, f.width());
        try std.testing.expectEqual(tc.exp_h, f.height());
    }

    // Hysteresis check
    {
        var f = pw.fb.Framebuffer.init(&storage.pixels);
        const r1 = f.resize(390, 844);
        try std.testing.expect(r1.changed and f.width() == 162 and f.height() == 352);
        const r2 = f.resize(390, 820);
        try std.testing.expect(!r2.changed and f.width() == 162 and f.height() == 352);
        const r3 = f.resize(390, 600);
        try std.testing.expect(r3.changed and f.width() == 192 and f.height() == 296);
    }

    // Clipping, scanlines, hline, blendAdd, blendAlpha
    {
        var f = pw.fb.Framebuffer.init(&storage.pixels);
        f.clear();
        f.putPx(-1, 0, 255, 255, 255);
        f.putPx(pw.config.base_w, 0, 255, 255, 255);
        f.blendAdd(0, -1, 10, 10, 10);
        f.blendAlpha(0, pw.config.base_h, 10, 10, 10, 0.5);

        f.putPx(2, 0, 160, 80, 40);
        f.putPx(2, 1, 160, 80, 40);
        try std.testing.expectEqual(pw.color.Abgr.fromRgb(160, 80, 40).toU32(), f.atConst(0, 2));
        try std.testing.expectEqual(pw.color.Abgr.fromRgb(140, 70, 35).toU32(), f.atConst(1, 2));

        f.drawHline(4, -3, 0, 80, 40, 20);
        const expected = pw.color.Abgr.fromRgb(80, 40, 20).toU32();
        try std.testing.expectEqual(expected, f.atConst(0, 0));
        try std.testing.expectEqual(expected, f.atConst(0, 4));
        try std.testing.expectEqual(@as(u32, 0), f.atConst(0, 5));

        f.blendAdd(0, 0, 20, 10, 5);
        try std.testing.expectEqual(pw.color.Abgr.fromRgb(100, 50, 25).toU32(), f.atConst(0, 0));
        f.blendAlpha(0, 0, 200, 150, 125, 0.5);
        try std.testing.expectEqual(pw.color.Abgr.fromRgb(150, 100, 75).toU32(), f.atConst(0, 0));
    }
}

test "input 150-tick oracle, non-finite pointer guard, and scene FrameCtx oracles" {
    // 150-tick bit-exact simulation state oracle
    {
        var sim: pw.input.SimState = .{};
        var rendered: i32 = 0;

        sim.onKey(1, 1);
        sim.onKey(2, 1);
        for (0..60) |_| rendered += @intFromBool(sim.advance(0.016));
        sim.onKey(1, 0);
        sim.onKey(2, 0);

        sim.onPtr(0, 7, 500.0, 400.0, 1920.0, 1080.0);
        sim.onPtr(1, 7, 300.0, 520.0, 1920.0, 1080.0);
        for (0..60) |_| rendered += @intFromBool(sim.advance(0.016));
        sim.onPtr(2, 7, 0.0, 0.0, 0.0, 0.0);

        for (0..30) |_| rendered += @intFromBool(sim.advance(0.008));

        try std.testing.expectEqual(@as(i32, 135), rendered);
        try std.testing.expectEqual(@as(u32, 0x400A_3D77), fbits(sim.elapsed));
        try std.testing.expectEqual(@as(u32, 0x4055_36A6), fbits(sim.journey_t));
        try std.testing.expectEqual(@as(u32, 0x3E6B_9F6C), fbits(sim.steer));
        try std.testing.expectEqual(@as(u32, 0x3EAB_5680), fbits(sim.throttle));
        try std.testing.expectEqual(@as(usize, 11), try auditFiniteFloats(sim));
    }

    // Regression: +/-INFINITY / NaN pointer coordinates must NEVER poison steer/throttle
    {
        const inf_v = std.math.inf(f32);
        const nan_v = std.math.nan(f32);
        var sim: pw.input.SimState = .{};
        sim.onPtr(0, 1, inf_v, 10.0, 390.0, 844.0);
        try std.testing.expect(!sim.drag_active);
        sim.onPtr(0, 1, 100.0, 100.0, 390.0, 844.0);
        sim.onPtr(1, 1, -inf_v, inf_v, 390.0, 844.0);
        try std.testing.expect(sim.advance(0.016));
        try std.testing.expect(pw.math.isFinite(sim.steer) and pw.math.isFinite(sim.throttle));
        sim.onPtr(0, 2, nan_v, 10.0, 320.0, 180.0);
        try std.testing.expect(pw.math.isFinite(sim.steer));
        try std.testing.expectEqual(@as(usize, 11), try auditFiniteFloats(sim));
    }

    // Biome partition of unity
    var step: i32 = -5;
    while (step <= 100) : (step += 1) {
        const t = @as(f32, @floatFromInt(step)) * 0.9;
        const w = pw.scene.BiomeWeights.at(t);
        const sum = w.valley + w.coast + w.alpine;
        try std.testing.expect(pw.math.absF(sum - 1.0) < 1e-6);
        try std.testing.expect(w.valley >= 0.0 and w.coast >= 0.0 and w.alpine >= 0.0);
    }
    try std.testing.expect(pw.scene.BiomeWeights.at(-10.0).eql(pw.scene.BiomeWeights.at(0.0)));

    // FrameCtx bit-exact oracles (transition & portrait)
    const trans = pw.scene.FrameCtx.make(320, 180, 13.0, 13.0, 0.2, 0.0);
    try std.testing.expectEqual(@as(u32, 0x3F00_0000), fbits(trans.weights.valley));
    try std.testing.expectEqual(@as(u32, 0x3F00_0000), fbits(trans.weights.coast));
    try std.testing.expectEqual(@as(u32, 0x3EAC_B28A), fbits(trans.curve));
    try std.testing.expectEqual(@as(u32, 0x401D_D9BA), fbits(trans.curve_drift));
    try std.testing.expectEqual(@as(u32, 0x435F_AAFE), fbits(trans.sun_x));
    try std.testing.expect(trans.fog.eql(.{ .r = 31, .g = 40, .b = 72 }));
    try std.testing.expectEqual(@as(usize, 17), try auditFiniteFloats(trans));

    const portrait = pw.scene.FrameCtx.make(162, 352, 20.0, 20.0, 0.3, 0.4);
    try std.testing.expectEqual(@as(i32, 203), portrait.horizon);
    try std.testing.expectEqual(@as(u32, 0x4315_0000), fbits(portrait.ground_h));
    try std.testing.expectEqual(@as(u32, 0x3F01_999A), fbits(portrait.w_scale));
    try std.testing.expectEqual(@as(u32, 0x3FF9_D89E), fbits(portrait.sky_scale));
    try std.testing.expectEqual(@as(u32, 0x4077_D968), fbits(portrait.cam_scale));
    try std.testing.expectEqual(@as(u32, 0x3F80_0000), fbits(portrait.weights.coast));
    try std.testing.expectEqual(@as(u32, 0xBF8A_8AFA), fbits(portrait.curve));
    try std.testing.expectEqual(@as(u32, 0x4004_F073), fbits(portrait.curve_drift));
    try std.testing.expectEqual(@as(u32, 0x42E4_6F2E), fbits(portrait.sun_x));
    try std.testing.expect(portrait.fog.eql(.{ .r = 54, .g = 34, .b = 68 }));
    try std.testing.expectEqual(@as(usize, 17), try auditFiniteFloats(portrait));
}
