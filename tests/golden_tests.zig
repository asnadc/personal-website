//! Complete bit-exact verification & golden oracle test suite
//! (comptime proofs, unit tests, layer checkpoints, full golden frames,
//!  150-tick simulation, and Zig comptime reflection audits).

const std = @import("std");
const pw = @import("pw");
const helpers = @import("helpers.zig");

inline fn fbits(x: f32) u32 {
    return @bitCast(x);
}

fn fnv1aFb(fb: *const pw.fb.Framebuffer) u64 {
    var h: u64 = 14_695_981_039_346_656_037;
    for (fb.pixels()) |v| {
        inline for ([4]u5{ 0, 8, 16, 24 }) |shift| {
            h ^= @as(u64, (v >> shift) & 0xFF);
            h *%= 1_099_511_628_211;
        }
    }
    return h;
}

/// Zig SoA reflection helper for enum tag count.
fn countEnumerators(comptime E: type) comptime_int {
    return @typeInfo(E).@"enum".field_names.len;
}

fn expectFbHash(fb: *const pw.fb.Framebuffer, expected: u64) !void {
    try std.testing.expectEqual(expected, fnv1aFb(fb));
}

// ============================================================================
// 1. Compile-time proofs (zero runtime cost)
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

    const valley = pw.scene.FrameCtx.make(pw.config.base_w, pw.config.base_h, 8.0, 8.0, 0.0, 0.0);
    std.debug.assert(valley.horizon == pw.config.base_horizon);
    std.debug.assert(fbits(valley.curve) == 0x3FB8_F0FC);
    std.debug.assert(fbits(valley.curve_drift) == 0x3FED_0123);
    std.debug.assert(fbits(valley.sun_x) == 0x4362_BDF5);
    std.debug.assert(valley.fog.eql(.{ .r = 8, .g = 46, .b = 76 }));

    // Pipeline & domain enum comptime invariants
    std.debug.assert(pw.layers.journey_layers.len == 11);
    std.debug.assert(countEnumerators(pw.layers.urban.BiomeKind) == 3);
    std.debug.assert(countEnumerators(pw.layers.urban.DistrictZone) == 3);
    std.debug.assert(countEnumerators(pw.layers.urban.Archetype) == 5);
    std.debug.assert(countEnumerators(pw.layers.urban.FacadeStyle) == 4);
}

// ============================================================================
// 2. Unit tests: math, color, framebuffer, input, scene
// ============================================================================

test "math and color bit-exact primitives" {
    const nan_v = std.math.nan(f32);
    const inf_v = std.math.inf(f32);

    try std.testing.expect(!pw.math.isFinite(nan_v));
    try std.testing.expect(!pw.math.isFinite(inf_v));
    try std.testing.expect(!pw.math.isFinite(-inf_v));
    try std.testing.expect(pw.math.isFinite(0.0));
    try std.testing.expectEqual(@as(u32, 0x0000_0000), fbits(pw.math.sqrtF(nan_v)));
    try std.testing.expectEqual(@as(u32, 0x0000_0000), fbits(pw.math.sqrtF(-inf_v)));
    try std.testing.expectEqual(@as(u32, 0x0000_0000), fbits(pw.math.sqrtF(-0.0)));
    try std.testing.expectEqual(@as(u32, 0x0000_0000), fbits(pw.math.sqrtF(0.0)));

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
    try std.testing.expect(base.blendAlpha(200, 100, 150, 0.0).eql(base));
    try std.testing.expect(base.blendAlpha(200, 100, 150, -0.5).eql(base));
    try std.testing.expect(base.blendAlpha(200, 100, 150, nan_v).eql(base));
    try std.testing.expect(base.blendAlpha(200, 100, 150, -inf_v).eql(base));
    try std.testing.expect(base.blendAlpha(200, 100, 150, 1.5).eql(pw.color.Abgr.fromRgb(200, 100, 150)));
    try std.testing.expect(base.blendAlpha(200, 100, 150, inf_v).eql(pw.color.Abgr.fromRgb(200, 100, 150)));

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
        .{ .vw = 1920, .vh = 1080, .exp_w = pw.config.base_w, .exp_h = pw.config.base_h },
        .{ .vw = 2560, .vh = 1080, .exp_w = pw.config.base_w, .exp_h = pw.config.base_h },
        .{ .vw = 800, .vh = 800, .exp_w = 240, .exp_h = 240 },
        .{ .vw = 390, .vh = 844, .exp_w = 162, .exp_h = 352 },
        .{ .vw = 200, .vh = 1000, .exp_w = 84, .exp_h = pw.config.max_h },
        .{ .vw = 1, .vh = 1, .exp_w = 240, .exp_h = 240 },
        .{ .vw = 0, .vh = -5, .exp_w = 240, .exp_h = 240 },
        .{ .vw = 1, .vh = std.math.maxInt(i32), .exp_w = pw.config.min_dim, .exp_h = pw.config.max_h },
        .{ .vw = std.math.maxInt(i32), .vh = 1, .exp_w = pw.config.base_w, .exp_h = pw.config.base_h },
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

    {
        var f = pw.fb.Framebuffer.init(&storage.pixels);
        const r1 = f.resize(390, 844);
        try std.testing.expect(r1.changed and f.width() == 162 and f.height() == 352);
        const r2 = f.resize(390, 820);
        try std.testing.expect(!r2.changed and f.width() == 162 and f.height() == 352);
        const r3 = f.resize(390, 600);
        try std.testing.expect(r3.changed and f.width() == 192 and f.height() == 296);
    }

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
        const nan_v = std.math.nan(f32);
        const inf_v = std.math.inf(f32);
        const before_blend = f.atConst(0, 0);
        f.blendAlpha(0, 0, 255, 255, 255, 0.0);
        f.blendAlpha(0, 0, 255, 255, 255, -0.5);
        f.blendAlpha(0, 0, 255, 255, 255, nan_v);
        f.blendAlpha(0, 0, 255, 255, 255, -inf_v);
        try std.testing.expectEqual(before_blend, f.atConst(0, 0));
        f.blendAlpha(0, 0, 220, 120, 60, inf_v);
        try std.testing.expectEqual(pw.color.Abgr.fromRgb(220, 120, 60).toU32(), f.atConst(0, 0));
    }
}

test "input 150-tick oracle, non-finite pointer guard, and scene FrameCtx oracles" {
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
        try std.testing.expectEqual(@as(usize, 11), try helpers.auditFiniteFloats(sim));
    }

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
        sim.onPtr(0, 2, nan_v, 10.0, @floatFromInt(pw.config.base_w), @floatFromInt(pw.config.base_h));
        try std.testing.expect(pw.math.isFinite(sim.steer));
        try std.testing.expectEqual(@as(usize, 11), try helpers.auditFiniteFloats(sim));

        var sim_dt: pw.input.SimState = .{};
        try std.testing.expect(sim_dt.advance(nan_v));
        try std.testing.expectEqual(@as(f32, 0.0), sim_dt.elapsed);
        try std.testing.expect(!sim_dt.advance(-0.5));
        try std.testing.expect(!sim_dt.advance(-inf_v));
        try std.testing.expect(sim_dt.advance(inf_v));
        try std.testing.expectEqual(@as(f32, 0.1), sim_dt.elapsed);
        try std.testing.expectEqual(@as(usize, 11), try helpers.auditFiniteFloats(sim_dt));
    }

    var step: i32 = -5;
    while (step <= 100) : (step += 1) {
        const t = @as(f32, @floatFromInt(step)) * 0.9;
        const w = pw.scene.BiomeWeights.at(t);
        const sum = w.valley + w.coast + w.alpine;
        try std.testing.expect(pw.math.absF(sum - 1.0) < 1e-6);
        try std.testing.expect(w.valley >= 0.0 and w.coast >= 0.0 and w.alpine >= 0.0);
    }
    try std.testing.expect(pw.scene.BiomeWeights.at(-10.0).eql(pw.scene.BiomeWeights.at(0.0)));

    const trans = pw.scene.FrameCtx.make(pw.config.base_w, pw.config.base_h, 13.0, 13.0, 0.2, 0.0);
    try std.testing.expectEqual(@as(u32, 0x3F00_0000), fbits(trans.weights.valley));
    try std.testing.expectEqual(@as(u32, 0x3F00_0000), fbits(trans.weights.coast));
    try std.testing.expectEqual(@as(u32, 0x3EAC_B28A), fbits(trans.curve));
    try std.testing.expectEqual(@as(u32, 0x401D_D9BA), fbits(trans.curve_drift));
    try std.testing.expectEqual(@as(u32, 0x435F_AAFE), fbits(trans.sun_x));
    try std.testing.expect(trans.fog.eql(.{ .r = 31, .g = 40, .b = 72 }));
    try std.testing.expectEqual(@as(usize, 17), try helpers.auditFiniteFloats(trans));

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
    try std.testing.expectEqual(@as(usize, 17), try helpers.auditFiniteFloats(portrait));
}

// ============================================================================
// 3. Layer-by-layer Coast (11) & Alpine (10) bit-exact oracle tests
// ============================================================================

test "coast 11 layers bit-exact checkpoints" {
    var storage: pw.fb.FramebufferStorage = .{};
    var fb = pw.fb.Framebuffer.init(&storage.pixels);
    _ = fb.resize(1920, 1080);
    const c = pw.scene.FrameCtx.make(fb.width(), fb.height(), 20.0, 20.0, 0.0, 0.0);

    pw.layers.sky.drawSky(&c, &fb);
    try expectFbHash(&fb, 0xF40E_D8E1_EB1A_A7E5);
    pw.layers.sky.drawStars(&c, &fb);
    try expectFbHash(&fb, 0xEF4A_D9CE_0FE4_0D69);
    pw.layers.sky.drawAurora(&c, &fb);
    try expectFbHash(&fb, 0xEF4A_D9CE_0FE4_0D69);
    pw.layers.sky.drawSunsetSun(&c, &fb);
    try expectFbHash(&fb, 0xA6AB_430A_BB56_3E4C);
    pw.layers.sky.drawClouds(&c, &fb);
    try expectFbHash(&fb, 0x541F_1B60_783D_E3C6);
    pw.layers.terrain.drawMountains(&c, &fb);
    try expectFbHash(&fb, 0xFFB0_55B6_45F9_7BCB);
    pw.layers.entities.drawBirds(&c, &fb);
    try expectFbHash(&fb, 0xB4F8_5411_DFC2_133C);
    pw.layers.terrain.drawGround(&c, &fb);
    try expectFbHash(&fb, 0x3B66_3C7F_A686_E267);
    pw.layers.urban.drawUrbanBlocks(&c, &fb);
    try expectFbHash(&fb, 0xE8B5_2C3C_69B4_82E6);
    pw.layers.entities.drawSnow(&c, &fb);
    try expectFbHash(&fb, 0xE8B5_2C3C_69B4_82E6);
    pw.layers.entities.drawVehicle(&c, &fb);
    try expectFbHash(&fb, 0x3F5C_3AB7_7275_D786);
}

test "alpine 10 layers bit-exact checkpoints" {
    var storage: pw.fb.FramebufferStorage = .{};
    var fb = pw.fb.Framebuffer.init(&storage.pixels);
    _ = fb.resize(1920, 1080);
    const c = pw.scene.FrameCtx.make(fb.width(), fb.height(), 35.0, 35.0, 0.0, 0.0);

    pw.layers.sky.drawSky(&c, &fb);
    try expectFbHash(&fb, 0x5BEA_8D54_6F2C_1E45);
    pw.layers.sky.drawStars(&c, &fb);
    try expectFbHash(&fb, 0x9920_BB0B_D3F5_992B);
    pw.layers.sky.drawAurora(&c, &fb);
    try expectFbHash(&fb, 0x208E_3A2D_7A9C_EF6A);
    pw.layers.sky.drawClouds(&c, &fb);
    try expectFbHash(&fb, 0x2DFB_835F_5FDC_8FEF);
    pw.layers.terrain.drawMountains(&c, &fb);
    try expectFbHash(&fb, 0x35F1_C278_0B78_A982);
    pw.layers.entities.drawBirds(&c, &fb);
    try expectFbHash(&fb, 0x2385_999E_D9EE_8D74);
    pw.layers.terrain.drawGround(&c, &fb);
    try expectFbHash(&fb, 0xBE0A_AFD4_4D17_9675);
    pw.layers.urban.drawUrbanBlocks(&c, &fb);
    try expectFbHash(&fb, 0x3D3F_254E_1B75_8602);
    pw.layers.entities.drawSnow(&c, &fb);
    try expectFbHash(&fb, 0x3A16_F05F_3C3D_ED6A);
    pw.layers.entities.drawVehicle(&c, &fb);
    try expectFbHash(&fb, 0xB54A_D021_825A_41D6);
}

// ============================================================================
// 4. Full 12 Golden Frames + 150-tick Engine Simulation
// ============================================================================

test "12 full golden frames bit-exact" {
    const GoldenScene = struct {
        vw: i32,
        vh: i32,
        t: f32,
        jt: f32,
        steer: f32,
        thr: f32,
        expected: u64,
    };

    const scenes = [_]GoldenScene{
        .{ .vw = 1920, .vh = 1080, .t = 0.05, .jt = 0.05, .steer = 0.00, .thr = 0.00, .expected = 0xACD2_8F81_4DFF_2194 },
        .{ .vw = 1920, .vh = 1080, .t = 1.50, .jt = 1.50, .steer = 0.00, .thr = 0.00, .expected = 0x8C09_D38D_FA1C_65C7 },
        .{ .vw = 1920, .vh = 1080, .t = 8.00, .jt = 8.00, .steer = 0.00, .thr = 0.00, .expected = 0x0B71_9164_327B_1C76 },
        .{ .vw = 1920, .vh = 1080, .t = 13.00, .jt = 13.00, .steer = 0.20, .thr = 0.00, .expected = 0x6425_173F_3A65_5FF6 },
        .{ .vw = 1920, .vh = 1080, .t = 20.00, .jt = 20.00, .steer = 0.00, .thr = 0.00, .expected = 0x3F5C_3AB7_7275_D786 },
        .{ .vw = 1920, .vh = 1080, .t = 28.00, .jt = 28.00, .steer = -0.30, .thr = 0.00, .expected = 0xF224_3FCA_1157_BD6D },
        .{ .vw = 1920, .vh = 1080, .t = 35.00, .jt = 35.00, .steer = 0.00, .thr = 0.00, .expected = 0xB54A_D021_825A_41D6 },
        .{ .vw = 1920, .vh = 1080, .t = 43.00, .jt = 43.00, .steer = 0.00, .thr = 0.00, .expected = 0x7ABE_F1AB_ECF0_0DE6 },
        .{ .vw = 1920, .vh = 1080, .t = 10.00, .jt = 10.00, .steer = 0.85, .thr = 0.95, .expected = 0x4DC3_F51F_AF98_279E },
        .{ .vw = 1920, .vh = 1080, .t = 22.00, .jt = 22.00, .steer = -0.75, .thr = -0.85, .expected = 0x179E_E627_B9B4_777A },
        .{ .vw = 390, .vh = 844, .t = 20.00, .jt = 20.00, .steer = 0.30, .thr = 0.40, .expected = 0xFAC2_55C9_3171_0C53 },
        .{ .vw = 1920, .vh = 1080, .t = 7.75, .jt = 7.75, .steer = 0.00, .thr = 0.00, .expected = 0xD0FE_7B5C_CD9F_A652 },
    };

    var storage: pw.fb.FramebufferStorage = .{};
    for (scenes) |s| {
        var fb = pw.fb.Framebuffer.init(&storage.pixels);
        _ = fb.resize(s.vw, s.vh);
        const c = pw.scene.FrameCtx.make(fb.width(), fb.height(), s.t, s.jt, s.steer, s.thr);
        try std.testing.expectEqual(@as(usize, 17), try helpers.auditFiniteFloats(c));
        pw.layers.renderJourney(&c, &fb);
        try expectFbHash(&fb, s.expected);
    }
}

test "full engine 150-tick simulation and unresized birth state" {
    // 150-tick interactive simulation
    {
        var owned: pw.engine.OwnedEngine = .{};
        owned.initInPlace();
        const eng = &owned.engine;
        const expected_base_packed = (@as(u32, @intCast(pw.config.base_w)) << 16) | @as(u32, @intCast(pw.config.base_h));
        try std.testing.expectEqual(expected_base_packed, eng.resize(1920, 1080));

        var rendered: i32 = 0;
        eng.onKey(1, 1);
        eng.onKey(2, 1);
        for (0..60) |_| rendered += eng.tick(0.016);
        eng.onKey(1, 0);
        eng.onKey(2, 0);

        eng.onPtr(0, 7, 500.0, 400.0, 1920.0, 1080.0);
        eng.onPtr(1, 7, 300.0, 520.0, 1920.0, 1080.0);
        for (0..60) |_| rendered += eng.tick(0.016);
        eng.onPtr(2, 7, 0.0, 0.0, 0.0, 0.0);

        for (0..30) |_| rendered += eng.tick(0.008);

        try std.testing.expectEqual(@as(i32, 135), rendered);
        try expectFbHash(&eng.fb, 0xB407_148E_08E4_6F43);
        try std.testing.expectEqual(@as(usize, 11), try helpers.auditFiniteFloats(eng.sim));
    }

    // Engine valid from birth without prior resize() (no ensure_dims() needed)
    {
        var owned: pw.engine.OwnedEngine = .{};
        owned.initInPlace();
        const eng = &owned.engine;
        try std.testing.expectEqual(@as(i32, 1), eng.tick(0.05));
        try std.testing.expectEqual(pw.config.base_w, eng.fb.width());
        try std.testing.expectEqual(pw.config.base_h, eng.fb.height());
        try expectFbHash(&eng.fb, 0xACD2_8F81_4DFF_2194);
    }
}

test {
    _ = @import("gfx3d_tests.zig");
}
