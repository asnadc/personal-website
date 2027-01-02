//! Unit tests and comptime proofs for the freestanding 3D micro-renderer (`src/gfx3d.zig`).

const std = @import("std");
const pw = @import("pw");
const helpers = @import("helpers.zig");

const g3d = pw.gfx3d;

// ============================================================================
// 1. Comptime geometry and symmetry proofs
// ============================================================================

const HalfWedge = g3d.MirroredMesh(
    &.{
        .{ .x = 0.0, .y = 0.5, .z = 1.0 },
        .{ .x = 0.0, .y = -0.2, .z = -1.0 },
        .{ .x = 1.0, .y = 0.0, .z = -1.0 },
    },
    &.{
        .{ .a = 0, .b = 2, .c = 1, .mat = 0 },
    },
);

comptime {
    // 2 centerline vertices shared + 1 right vertex mirrored => 4 vertices, 2 triangles
    std.debug.assert(HalfWedge.verts.len == 4);
    std.debug.assert(HalfWedge.tris.len == 2);
    std.debug.assert(HalfWedge.verts[3].x == -1.0);
    std.debug.assert(HalfWedge.verts[3].y == 0.0);
    std.debug.assert(HalfWedge.verts[3].z == -1.0);

    // Mirrored triangle must flip winding so both normals point upward (+Y)
    const t0 = HalfWedge.tris[0];
    const n0 = g3d.Vec3.cross(
        HalfWedge.verts[t0.b].sub(HalfWedge.verts[t0.a]),
        HalfWedge.verts[t0.c].sub(HalfWedge.verts[t0.a]),
    );
    const t1 = HalfWedge.tris[1];
    const n1 = g3d.Vec3.cross(
        HalfWedge.verts[t1.b].sub(HalfWedge.verts[t1.a]),
        HalfWedge.verts[t1.c].sub(HalfWedge.verts[t1.a]),
    );
    std.debug.assert(n0.y > 0.0 and n1.y > 0.0);
    std.debug.assert(n0.x == -n1.x and n0.y == n1.y and n0.z == n1.z);
}

// ============================================================================
// 2. Vector, rotation, and perspective projection tests
// ============================================================================

test "gfx3d Vec3 and Mat3 Euler orientation semantics" {
    const a: g3d.Vec3 = .{ .x = 1.0, .y = 0.0, .z = 0.0 };
    const b: g3d.Vec3 = .{ .x = 0.0, .y = 1.0, .z = 0.0 };
    const c = g3d.Vec3.cross(a, b);
    try std.testing.expectEqual(@as(f32, 0.0), c.x);
    try std.testing.expectEqual(@as(f32, 0.0), c.y);
    try std.testing.expectEqual(@as(f32, 1.0), c.z);

    const zero_v: g3d.Vec3 = .{};
    try std.testing.expectEqual(@as(f32, 0.0), zero_v.normalize().lenSq());
    const nan_v: g3d.Vec3 = .{ .x = std.math.nan(f32), .y = 1.0, .z = 0.0 };
    try std.testing.expectEqual(@as(f32, 0.0), nan_v.normalize().lenSq());

    // Identity rotation preserves axes within fastSin precision
    const id = g3d.Mat3.fromEuler(0.0, 0.0, 0.0);
    const nose: g3d.Vec3 = .{ .x = 0.0, .y = 0.0, .z = 1.0 };
    const wing_r: g3d.Vec3 = .{ .x = 1.0, .y = 0.0, .z = 0.0 };
    const id_nose = id.mulVec(nose);
    try std.testing.expect(pw.math.absF(id_nose.z - 1.0) < 1.0e-3);

    // Positive pitch raises nose (+Y)
    const pitched = g3d.Mat3.fromEuler(0.5, 0.0, 0.0).mulVec(nose);
    try std.testing.expect(pitched.y > 0.4 and pitched.z > 0.8);

    // Positive yaw turns nose right (+X)
    const yawed = g3d.Mat3.fromEuler(0.0, 0.5, 0.0).mulVec(nose);
    try std.testing.expect(yawed.x > 0.4 and yawed.z > 0.8);

    // Positive roll banks right wing downward (-Y)
    const rolled = g3d.Mat3.fromEuler(0.0, 0.0, 0.5).mulVec(wing_r);
    try std.testing.expect(rolled.y < -0.4 and rolled.x > 0.8);

    // Combined Euler rotation must remain orthonormal with determinant +1
    const rot = g3d.Mat3.fromEuler(0.3, 0.5, 0.7);
    const rows = [3]g3d.Vec3{ rot.r0, rot.r1, rot.r2 };
    for (0..3) |i| {
        for (0..3) |j| {
            const expected: f32 = if (i == j) 1.0 else 0.0;
            try std.testing.expect(pw.math.absF(g3d.Vec3.dot(rows[i], rows[j]) - expected) < 5.0e-3);
        }
    }
    const det = g3d.Vec3.dot(rot.r0, g3d.Vec3.cross(rot.r1, rot.r2));
    try std.testing.expect(pw.math.absF(det - 1.0) < 5.0e-3);

    // Hostile non-finite / extreme Euler angles degrade safely to finite identity
    const hostile = g3d.Mat3.fromEuler(std.math.nan(f32), std.math.inf(f32), 1.0e12);
    const safe_v = hostile.mulVec(nose);
    try std.testing.expectEqual(@as(usize, 3), try helpers.auditFiniteFloats(safe_v));
    try std.testing.expect(pw.math.absF(safe_v.z - 1.0) < 1.0e-3);
}

test "gfx3d camera projection and near-plane rejection" {
    const cam: g3d.Camera = .{
        .origin_x = 160.0,
        .origin_y = 90.0,
        .focal = 200.0,
        .near_z = 0.5,
    };

    const sp = cam.project(.{ .x = 1.0, .y = 0.5, .z = 4.0 }) orelse return error.ExpectedProjection;
    try std.testing.expect(pw.math.absF(sp.x - 210.0) < 1.0e-4);
    try std.testing.expect(pw.math.absF(sp.y - 65.0) < 1.0e-4);
    try std.testing.expectEqual(@as(f32, 4.0), sp.z);

    // Behind or before near plane, or non-finite => null
    try std.testing.expectEqual(@as(?g3d.ScreenPoint, null), cam.project(.{ .x = 0.0, .y = 0.0, .z = 0.49 }));
    try std.testing.expectEqual(@as(?g3d.ScreenPoint, null), cam.project(.{ .x = 0.0, .y = 0.0, .z = -2.0 }));
    try std.testing.expectEqual(@as(?g3d.ScreenPoint, null), cam.project(.{ .x = std.math.nan(f32), .y = 0.0, .z = 5.0 }));
    try std.testing.expectEqual(@as(?g3d.ScreenPoint, null), cam.project(.{ .x = 0.0, .y = std.math.inf(f32), .z = 5.0 }));
}

// ============================================================================
// 3. Shading model tests
// ============================================================================

test "gfx3d lighting differentiates lit vs shadowed facets and responds to thruster bounce" {
    const rig: g3d.LightRig = .{
        .key_dir = .{ .x = 0.0, .y = 1.0, .z = -0.3 },
        .key_color = .{ .r = 1.0, .g = 0.9, .b = 0.8 },
        .sky_color = .{ .r = 0.30, .g = 0.40, .b = 0.55 },
        .ground_color = .{ .r = 0.10, .g = 0.12, .b = 0.18 },
        .rim_color = .{ .r = 40.0, .g = 80.0, .b = 120.0 },
        .thruster_pos = .{ .x = 0.0, .y = 0.0, .z = 4.0 },
        .thruster_color = .{ .r = 0.0, .g = 0.0, .b = 0.0 },
    };
    const mat: g3d.Material = .{
        .base = .{ .r = 120, .g = 140, .b = 180 },
        .spec = 128,
        .shininess_pow2 = 3,
        .emissive = 0,
    };

    const top_col = g3d.shadeFace(.{ .x = 0.0, .y = 1.0, .z = 0.0 }, .{ .x = 0.0, .y = 0.0, .z = 5.0 }, &mat, &rig);
    const bot_col = g3d.shadeFace(.{ .x = 0.0, .y = -1.0, .z = 0.0 }, .{ .x = 0.0, .y = 0.0, .z = 5.0 }, &mat, &rig);
    try std.testing.expect(top_col.r > bot_col.r and top_col.g > bot_col.g and top_col.b > bot_col.b);

    // Enabling thruster bounce boosts facets facing the thruster
    var boost_rig = rig;
    boost_rig.thruster_color = .{ .r = 0.2, .g = 0.9, .b = 1.2 };
    const rear_no_boost = g3d.shadeFace(.{ .x = 0.0, .y = 0.0, .z = -1.0 }, .{ .x = 0.0, .y = 0.0, .z = 4.6 }, &mat, &rig);
    const rear_boost = g3d.shadeFace(.{ .x = 0.0, .y = 0.0, .z = -1.0 }, .{ .x = 0.0, .y = 0.0, .z = 4.6 }, &mat, &boost_rig);
    try std.testing.expect(rear_boost.b > rear_no_boost.b + 40.0);

    // Emissive material remains bright even facing away from key light
    const glow_mat: g3d.Material = .{
        .base = .{ .r = 255, .g = 100, .b = 40 },
        .spec = 0,
        .emissive = 255,
    };
    const glow_col = g3d.shadeFace(.{ .x = 0.0, .y = -1.0, .z = 0.0 }, .{ .x = 0.0, .y = 0.0, .z = 5.0 }, &glow_mat, &rig);
    try std.testing.expect(glow_col.r >= 255.0);
}

// ============================================================================
// 4. Watertight rasterizer, backface culling, and depth-sort tests
// ============================================================================

test "gfx3d fillTriangleDithered covers exact quad seam without cracks and clips safely" {
    var storage: pw.fb.FramebufferStorage = .{};
    var fb = pw.fb.Framebuffer.init(&storage.pixels);
    fb.clear();

    // Split a 20x10 rectangle [10..30) x [20..30) into two triangles along its diagonal
    const col: pw.color.ColorF = .{ .r = 120.0, .g = 160.0, .b = 200.0 };
    const tl: g3d.ScreenPoint = .{ .x = 10.0, .y = 20.0, .z = 5.0 };
    const tr: g3d.ScreenPoint = .{ .x = 30.0, .y = 20.0, .z = 5.0 };
    const br: g3d.ScreenPoint = .{ .x = 30.0, .y = 30.0, .z = 5.0 };
    const bl: g3d.ScreenPoint = .{ .x = 10.0, .y = 30.0, .z = 5.0 };

    g3d.fillTriangleDithered(&fb, tl, tr, br, col, 0);
    g3d.fillTriangleDithered(&fb, tl, br, bl, col, 0);

    var y: i32 = 19;
    while (y <= 30) : (y += 1) {
        var x: i32 = 9;
        while (x <= 30) : (x += 1) {
            const inside = (x >= 10 and x < 30 and y >= 20 and y < 30);
            if (inside) {
                const expected = pw.color.Abgr.fromScannedRgb(120, 160, 200, pw.color.scanFactor(y)).toU32();
                try std.testing.expectEqual(expected, fb.atConst(y, x));
            } else {
                try std.testing.expectEqual(@as(u32, 0), fb.atConst(y, x));
            }
        }
    }

    // Extreme off-screen / non-finite triangles must never panic
    const inf_v = std.math.inf(f32);
    const nan_v = std.math.nan(f32);
    g3d.fillTriangleDithered(&fb, .{ .x = -1.0e20, .y = -1.0e20, .z = 1.0 }, .{ .x = 1.0e20, .y = -1.0e20, .z = 1.0 }, .{ .x = 0.0, .y = 1.0e20, .z = 1.0 }, col, 2);
    g3d.fillTriangleDithered(&fb, .{ .x = nan_v, .y = 10.0, .z = 1.0 }, tr, br, col, 1);
    g3d.fillTriangleDithered(&fb, .{ .x = inf_v, .y = 10.0, .z = 1.0 }, tr, br, col, 1);
}

test "gfx3d renderMesh enforces backface culling, double-sided faces, and Painter depth sort" {
    var storage: pw.fb.FramebufferStorage = .{};
    var fb = pw.fb.Framebuffer.init(&storage.pixels);
    fb.clear();

    const cam: g3d.Camera = .{
        .origin_x = 160.0,
        .origin_y = 90.0,
        .focal = 200.0,
    };
    const rot = g3d.Mat3.fromEuler(0.0, 0.0, 0.0);

    // Pure unlit emissive rig (lit = 1.0 exact) to isolate culling and depth-sort invariants
    const unlit_rig: g3d.LightRig = .{
        .key_dir = .{ .x = 0.0, .y = 0.0, .z = -1.0 },
        .key_color = .{},
        .sky_color = .{},
        .ground_color = .{},
        .rim_color = .{},
    };

    const mats = [_]g3d.Material{
        .{ .base = .{ .r = 220, .g = 40, .b = 40 }, .spec = 0, .emissive = 255 }, // 0: red near
        .{ .base = .{ .r = 40, .g = 60, .b = 220 }, .spec = 0, .emissive = 255 }, // 1: blue far
        .{ .base = .{ .r = 40, .g = 220, .b = 60 }, .spec = 0, .emissive = 255, .double_sided = true }, // 2: green double-sided
    };

    // Near red triangle at z=4 (submitted BEFORE far blue triangle at z=6 to prove depth sort)
    // Plus a back-facing triangle at z=3 (must be culled unless double-sided)
    const verts = [_]g3d.Vec3{
        // Front-facing CW at z=4 (red, y in [60, 120))
        .{ .x = 0.0, .y = 0.6, .z = 4.0 },
        .{ .x = 0.6, .y = -0.6, .z = 4.0 },
        .{ .x = -0.6, .y = -0.6, .z = 4.0 },
        // Front-facing CW at z=6 (blue, larger, y in [50, 130))
        .{ .x = 0.0, .y = 1.2, .z = 6.0 },
        .{ .x = 1.2, .y = -1.2, .z = 6.0 },
        .{ .x = -1.2, .y = -1.2, .z = 6.0 },
        // Back-facing CCW at z=3 (culled unless double-sided, y in [63.3, 116.7))
        .{ .x = 0.0, .y = 0.4, .z = 3.0 },
        .{ .x = -0.4, .y = -0.4, .z = 3.0 },
        .{ .x = 0.4, .y = -0.4, .z = 3.0 },
    };
    const tris_culled = [_]g3d.Tri{
        .{ .a = 0, .b = 1, .c = 2, .mat = 0 },
        .{ .a = 3, .b = 4, .c = 5, .mat = 1 },
        .{ .a = 6, .b = 7, .c = 8, .mat = 0 }, // back-facing single-sided => culled
    };

    g3d.renderMesh(16, 16, &fb, &cam, &rot, .{}, 1.0, &verts, &tris_culled, &mats, &unlit_rig, 0);

    // Outer lower pixel (160, 124) proves far blue triangle was rendered
    try std.testing.expectEqual(pw.color.Abgr.fromRgb(40, 60, 220).toU32(), fb.atConst(124, 160));
    // Center pixel (160, 90) proves near red overpainted far blue and z=3 back-facing tri was culled
    try std.testing.expectEqual(pw.color.Abgr.fromRgb(220, 40, 40).toU32(), fb.atConst(90, 160));

    // Render the same z=3 back-facing triangle with double_sided green material => must cover center
    const tris_ds = [_]g3d.Tri{
        .{ .a = 6, .b = 7, .c = 8, .mat = 2 },
    };
    g3d.renderMesh(16, 16, &fb, &cam, &rot, .{}, 1.0, &verts, &tris_ds, &mats, &unlit_rig, 0);
    try std.testing.expectEqual(pw.color.Abgr.fromRgb(40, 220, 60).toU32(), fb.atConst(90, 160));
}
