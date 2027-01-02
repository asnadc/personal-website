//! Freestanding 3D micro-renderer for the asnadc.com procedural Wasm engine.
//! Left-handed screen-aligned coordinates (+X right, +Y up, +Z forward depth):
//! - zero heap allocation (all scratch buffers live on the stack)
//! - zero libm (reuses math.fastSin, native Wasm MVP @sqrt/@floor/@ceil)
//! - comptime bilateral half-mesh mirroring for compact .rodata
//! - directional + hemisphere + Blinn-Phong + Fresnel rim + local thruster lighting
//! - watertight scanline triangle rasterization with 4x4 Bayer ordered dithering

const std = @import("std");
const color = @import("color.zig");
const config = @import("config.zig");
const fb_mod = @import("fb.zig");
const math = @import("math.zig");

pub const Vec3 = struct {
    x: f32 = 0.0,
    y: f32 = 0.0,
    z: f32 = 0.0,

    pub inline fn add(a: Vec3, b: Vec3) Vec3 {
        return .{ .x = a.x + b.x, .y = a.y + b.y, .z = a.z + b.z };
    }

    pub inline fn sub(a: Vec3, b: Vec3) Vec3 {
        return .{ .x = a.x - b.x, .y = a.y - b.y, .z = a.z - b.z };
    }

    pub inline fn scale(v: Vec3, s: f32) Vec3 {
        return .{ .x = v.x * s, .y = v.y * s, .z = v.z * s };
    }

    pub inline fn neg(v: Vec3) Vec3 {
        return .{ .x = -v.x, .y = -v.y, .z = -v.z };
    }

    pub inline fn dot(a: Vec3, b: Vec3) f32 {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }

    pub inline fn cross(a: Vec3, b: Vec3) Vec3 {
        return .{
            .x = a.y * b.z - a.z * b.y,
            .y = a.z * b.x - a.x * b.z,
            .z = a.x * b.y - a.y * b.x,
        };
    }

    pub inline fn lenSq(v: Vec3) f32 {
        return dot(v, v);
    }

    pub inline fn isFinite(v: Vec3) bool {
        return math.isFinite(v.x) and math.isFinite(v.y) and math.isFinite(v.z);
    }

    pub fn normalize(v: Vec3) Vec3 {
        const l2 = v.lenSq();
        if (!(l2 > 1.0e-12) or !math.isFinite(l2)) return .{};
        const inv = 1.0 / math.sqrtF(l2);
        return v.scale(inv);
    }
};

inline fn safeAngle(a: f32) f32 {
    if (!(math.absF(a) <= 1.0e6)) return 0.0;
    return a;
}

inline fn fastCos(a: f32) f32 {
    return math.fastSin(a + config.frac_pi_2);
}

/// Row-major 3x3 rotation matrix.
pub const Mat3 = struct {
    r0: Vec3,
    r1: Vec3,
    r2: Vec3,

    /// Compose R = Ry(yaw) * Rx(pitch) * Rz(roll) in left-handed coordinates:
    /// - positive pitch tilts nose (+Z) upward toward +Y
    /// - positive yaw turns nose (+Z) rightward toward +X
    /// - positive roll banks right wing (+X) downward toward -Y
    pub fn fromEuler(pitch_in: f32, yaw_in: f32, roll_in: f32) Mat3 {
        const p = safeAngle(pitch_in);
        const y = safeAngle(yaw_in);
        const r = safeAngle(roll_in);

        const sp = math.fastSin(p);
        const cp = fastCos(p);
        const sy = math.fastSin(y);
        const cy = fastCos(y);
        const sr = math.fastSin(r);
        const cr = fastCos(r);

        return .{
            .r0 = .{
                .x = cy * cr + sy * sp * sr,
                .y = cy * sr - sy * sp * cr,
                .z = sy * cp,
            },
            .r1 = .{
                .x = -cp * sr,
                .y = cp * cr,
                .z = sp,
            },
            .r2 = .{
                .x = -sy * cr + cy * sp * sr,
                .y = -sy * sr - cy * sp * cr,
                .z = cy * cp,
            },
        };
    }

    pub fn mulVec(self: *const Mat3, v: Vec3) Vec3 {
        return .{
            .x = Vec3.dot(self.r0, v),
            .y = Vec3.dot(self.r1, v),
            .z = Vec3.dot(self.r2, v),
        };
    }
};

/// Transform a local-space 3D vertex or socket into view space.
pub inline fn transformPoint(rot: *const Mat3, pos: Vec3, scale_val: f32, local: Vec3) Vec3 {
    return rot.mulVec(local.scale(scale_val)).add(pos);
}

pub const ScreenPoint = struct {
    x: f32,
    y: f32,
    z: f32,

    pub inline fn isFinite(self: ScreenPoint) bool {
        return math.isFinite(self.x) and math.isFinite(self.y);
    }
};

pub const Camera = struct {
    origin_x: f32,
    origin_y: f32,
    focal: f32,
    near_z: f32 = 0.25,

    pub fn project(self: *const Camera, p: Vec3) ?ScreenPoint {
        if (!p.isFinite() or !math.isFinite(self.focal) or !math.isFinite(self.near_z)) return null;
        const nz = if (self.near_z > 1.0e-4) self.near_z else 1.0e-4;
        if (!(p.z >= nz)) return null;
        const inv_z = self.focal / p.z;
        const sx = self.origin_x + p.x * inv_z;
        const sy = self.origin_y - p.y * inv_z;
        if (!math.isFinite(sx) or !math.isFinite(sy)) return null;
        return .{ .x = sx, .y = sy, .z = p.z };
    }
};

/// Compact indexed triangle referencing vertex and material tables (4 bytes in .rodata).
pub const Tri = struct {
    a: u8,
    b: u8,
    c: u8,
    mat: u8,
};

comptime {
    if (@sizeOf(Tri) != 4) @compileError("Tri must remain 4 bytes for compact .rodata");
}

/// Compact per-surface shading descriptor (7 bytes, 1-byte aligned).
pub const Material = struct {
    base: color.Rgb8,
    spec: u8 = 64,
    shininess_pow2: u8 = 3,
    emissive: u8 = 0,
    double_sided: bool = false,
};

/// Scene-coupled lighting rig passed by `*const` pointer.
pub const LightRig = struct {
    key_dir: Vec3,
    key_color: color.ColorF,
    sky_color: color.ColorF,
    ground_color: color.ColorF,
    rim_color: color.ColorF,
    thruster_pos: Vec3 = .{},
    thruster_color: color.ColorF = .{},
};

/// Evaluate hemisphere ambient + key diffuse + Blinn-Phong specular + Fresnel rim
/// + local thruster bounce + self-emission for a single oriented facet.
pub fn shadeFace(normal: Vec3, center: Vec3, mat: *const Material, rig: *const LightRig) color.ColorF {
    const base = mat.base.toF();
    const n = normal.normalize();
    if (n.lenSq() == 0.0) return base;

    const hemi_t = math.clampF(0.5 + 0.5 * n.y, 0.0, 1.0);
    const ambient = color.lerpColor(rig.ground_color, rig.sky_color, hemi_t);

    const key_dir = rig.key_dir.normalize();
    const ndotl = math.maxF(Vec3.dot(n, key_dir), 0.0);

    const view_dir = center.neg().normalize();
    const half_vec = key_dir.add(view_dir).normalize();
    const ndoth = math.maxF(Vec3.dot(n, half_vec), 0.0);

    var spec_pow = ndoth;
    const steps: u8 = if (mat.shininess_pow2 > 5) 5 else mat.shininess_pow2;
    var s: u8 = 0;
    while (s < steps) : (s += 1) {
        spec_pow *= spec_pow;
    }
    const spec_k = spec_pow * (@as(f32, @floatFromInt(mat.spec)) * (1.0 / 255.0));

    const ndotv = math.clampF(Vec3.dot(n, view_dir), 0.0, 1.0);
    const fresnel_base = 1.0 - ndotv;
    const fresnel = fresnel_base * fresnel_base;

    var thr_k: f32 = 0.0;
    if (rig.thruster_color.r > 0.0 or rig.thruster_color.g > 0.0 or rig.thruster_color.b > 0.0) {
        const to_thr = rig.thruster_pos.sub(center);
        const d2 = to_thr.lenSq();
        if (math.isFinite(d2) and d2 > 1.0e-6) {
            const thr_dir = to_thr.scale(1.0 / math.sqrtF(d2));
            const ndott = math.maxF(Vec3.dot(n, thr_dir), 0.0);
            thr_k = ndott / (1.0 + d2 * 1.4);
        }
    }

    const em = @as(f32, @floatFromInt(mat.emissive)) * (1.0 / 255.0);
    const lit_r = ambient.r + rig.key_color.r * ndotl + rig.thruster_color.r * thr_k + em;
    const lit_g = ambient.g + rig.key_color.g * ndotl + rig.thruster_color.g * thr_k + em;
    const lit_b = ambient.b + rig.key_color.b * ndotl + rig.thruster_color.b * thr_k + em;

    return .{
        .r = base.r * lit_r + (rig.key_color.r * 255.0) * spec_k + rig.rim_color.r * fresnel,
        .g = base.g * lit_g + (rig.key_color.g * 255.0) * spec_k + rig.rim_color.g * fresnel,
        .b = base.b * lit_b + (rig.key_color.b * 255.0) * spec_k + rig.rim_color.b * fresnel,
    };
}

inline fn interpEdgeX(xa: f32, ya: f32, xb: f32, yb: f32, yc: f32) f32 {
    const dy = yb - ya;
    if (!(dy > 1.0e-6)) return xa;
    const t = math.clampF((yc - ya) / dy, 0.0, 1.0);
    return xa * (1.0 - t) + xb * t;
}

/// Watertight scanline triangle rasterizer with top-left fill convention,
/// strict viewport clipping, CRT scanline attenuation, and 4x4 Bayer dithering.
/// `dither_scale`: 0 disables dithering, 1 applies subtle +/-4 LSB, 2 applies +/-8 LSB.
pub fn fillTriangleDithered(
    fb: *fb_mod.Framebuffer,
    p0: ScreenPoint,
    p1: ScreenPoint,
    p2: ScreenPoint,
    col: color.ColorF,
    dither_scale: i32,
) void {
    if (!p0.isFinite() or !p1.isFinite() or !p2.isFinite() or
        !math.isFinite(col.r) or !math.isFinite(col.g) or !math.isFinite(col.b))
    {
        return;
    }

    var v0 = p0;
    var v1 = p1;
    var v2 = p2;
    if (v0.y > v1.y) std.mem.swap(ScreenPoint, &v0, &v1);
    if (v1.y > v2.y) std.mem.swap(ScreenPoint, &v1, &v2);
    if (v0.y > v1.y) std.mem.swap(ScreenPoint, &v0, &v1);

    const fb_w = fb.width();
    const fb_h = fb.height();
    const w_f: f32 = @floatFromInt(fb_w);
    const h_f: f32 = @floatFromInt(fb_h);
    if (!(v0.y < h_f) or !(v2.y > 0.0)) return;

    const y_start: i32 = @intFromFloat(math.clampF(@ceil(v0.y - 0.5), 0.0, h_f));
    const y_end: i32 = @intFromFloat(math.clampF(@ceil(v2.y - 0.5), 0.0, h_f));
    if (y_start >= y_end) return;

    const br: i32 = @intFromFloat(math.clampF(col.r, -256.0, 512.0));
    const bg: i32 = @intFromFloat(math.clampF(col.g, -256.0, 512.0));
    const bb: i32 = @intFromFloat(math.clampF(col.b, -256.0, 512.0));
    const d_scale = math.clampI(dither_scale, 0, 4);

    var y = y_start;
    while (y < y_end) : (y += 1) {
        const yc = @as(f32, @floatFromInt(y)) + 0.5;
        var xl = interpEdgeX(v0.x, v0.y, v2.x, v2.y, yc);
        var xr = if (yc < v1.y)
            interpEdgeX(v0.x, v0.y, v1.x, v1.y, yc)
        else
            interpEdgeX(v1.x, v1.y, v2.x, v2.y, yc);

        if (!math.isFinite(xl) or !math.isFinite(xr)) continue;
        if (xl > xr) std.mem.swap(f32, &xl, &xr);
        if (!(xl < w_f) or !(xr > 0.0)) continue;

        const xs: usize = @intFromFloat(math.clampF(@ceil(xl - 0.5), 0.0, w_f));
        const xe: usize = @intFromFloat(math.clampF(@ceil(xr - 0.5), 0.0, w_f));
        if (xs >= xe) continue;

        const scan = color.scanFactor(y);
        const dst = fb.row(y);
        if (d_scale == 0) {
            const packed_px = color.Abgr.fromScannedRgb(br, bg, bb, scan).toU32();
            for (dst[xs..xe]) |*px| {
                px.* = packed_px;
            }
        } else {
            const bayer_row = color.bayer[@intCast(y & 3)];
            var x = xs;
            while (x < xe) : (x += 1) {
                const d = (@as(i32, bayer_row[x & 3]) * d_scale) >> 1;
                dst[x] = color.Abgr.fromScannedRgb(br + d, bg + d, bb + d, scan).toU32();
            }
        }
    }
}

/// Comptime bilateral half-mesh builder: takes right-half vertices (`x >= 0`) and triangles,
/// shares centerline vertices (`x == 0`), mirrors `x > 0` vertices across `X = 0`,
/// and flips mirrored triangle winding to preserve outward normals.
pub fn MirroredMesh(comptime half_verts: []const Vec3, comptime half_tris: []const Tri) type {
    comptime {
        if (half_verts.len == 0) @compileError("MirroredMesh requires at least one vertex");
        if (half_verts.len > 256) @compileError("MirroredMesh exceeds u8 vertex index capacity");
        var v_count: usize = half_verts.len;
        var mirror_map: [half_verts.len]u8 = undefined;
        for (half_verts, 0..) |v, i| {
            if (v.x < 0.0) @compileError("Half-mesh vertices must satisfy x >= 0");
            if (v.x > 0.0) {
                if (v_count >= 256) @compileError("MirroredMesh exceeds u8 vertex index capacity");
                mirror_map[i] = @intCast(v_count);
                v_count += 1;
            } else {
                mirror_map[i] = @intCast(i);
            }
        }

        var t_count: usize = half_tris.len;
        for (half_tris) |t| {
            if (t.a >= half_verts.len or t.b >= half_verts.len or t.c >= half_verts.len) {
                @compileError("MirroredMesh triangle index out of range");
            }
            if (t.a == t.b or t.b == t.c or t.a == t.c) {
                @compileError("MirroredMesh triangle has duplicate vertex indices");
            }
            if (mirror_map[t.a] != t.a or mirror_map[t.b] != t.b or mirror_map[t.c] != t.c) {
                t_count += 1;
            }
        }

        var out_verts: [v_count]Vec3 = undefined;
        for (half_verts, 0..) |v, i| {
            out_verts[i] = v;
            if (v.x > 0.0) {
                out_verts[mirror_map[i]] = .{ .x = -v.x, .y = v.y, .z = v.z };
            }
        }

        var out_tris: [t_count]Tri = undefined;
        var out_t: usize = 0;
        for (half_tris) |t| {
            out_tris[out_t] = t;
            out_t += 1;
            if (mirror_map[t.a] != t.a or mirror_map[t.b] != t.b or mirror_map[t.c] != t.c) {
                out_tris[out_t] = .{
                    .a = mirror_map[t.a],
                    .b = mirror_map[t.c],
                    .c = mirror_map[t.b],
                    .mat = t.mat,
                };
                out_t += 1;
            }
        }

        const final_verts = out_verts;
        const final_tris = out_tris;
        return struct {
            pub const verts = final_verts;
            pub const tris = final_tris;
        };
    }
}

const DrawTri = struct {
    tri_idx: u16,
    avg_z: f32,
    col: color.ColorF,
};

/// Render an indexed 3D mesh purely on the stack (backface culling, Painter's Algorithm
/// depth sort, scene lighting, and Bayer-dithered scanline rasterization).
pub fn renderMesh(
    comptime max_verts: usize,
    comptime max_tris: usize,
    fb: *fb_mod.Framebuffer,
    cam: *const Camera,
    rot: *const Mat3,
    pos: Vec3,
    scale_val: f32,
    verts: []const Vec3,
    tris: []const Tri,
    materials: []const Material,
    rig: *const LightRig,
    dither_scale: i32,
) void {
    comptime {
        if (max_tris > std.math.maxInt(u16)) @compileError("renderMesh max_tris exceeds u16");
    }
    if (verts.len > max_verts or tris.len > max_tris) return;
    if (!pos.isFinite() or !math.isFinite(scale_val)) return;

    var view_verts: [max_verts]Vec3 = undefined;
    var screen_verts: [max_verts]?ScreenPoint = undefined;
    for (verts, 0..) |v, i| {
        const vp = transformPoint(rot, pos, scale_val, v);
        view_verts[i] = vp;
        screen_verts[i] = cam.project(vp);
    }

    var draw_list: [max_tris]DrawTri = undefined;
    var draw_count: usize = 0;

    for (tris, 0..) |t, ti| {
        if (t.a >= verts.len or t.b >= verts.len or t.c >= verts.len or t.mat >= materials.len) continue;
        if (screen_verts[t.a] == null or screen_verts[t.b] == null or screen_verts[t.c] == null) continue;

        const va = view_verts[t.a];
        const vb = view_verts[t.b];
        const vc = view_verts[t.c];

        var n = Vec3.cross(vb.sub(va), vc.sub(va));
        const n_l2 = n.lenSq();
        if (!(n_l2 > 1.0e-12) or !math.isFinite(n_l2)) continue;

        const mat = &materials[t.mat];
        const facing = Vec3.dot(n, va);
        if (!math.isFinite(facing)) continue;
        if (!(facing < 0.0)) {
            if (!mat.double_sided) continue;
            n = n.neg();
        }

        const center = Vec3.scale(va.add(vb).add(vc), 1.0 / 3.0);
        const avg_z = center.z;
        if (!math.isFinite(avg_z)) continue;

        const shaded = shadeFace(n, center, mat, rig);
        draw_list[draw_count] = .{
            .tri_idx = @intCast(ti),
            .avg_z = avg_z,
            .col = shaded,
        };
        draw_count += 1;
    }

    // Deterministic back-to-front insertion sort (largest avg_z first).
    var i: usize = 1;
    while (i < draw_count) : (i += 1) {
        const key = draw_list[i];
        var j = i;
        while (j > 0 and draw_list[j - 1].avg_z < key.avg_z) : (j -= 1) {
            draw_list[j] = draw_list[j - 1];
        }
        draw_list[j] = key;
    }

    for (draw_list[0..draw_count]) |item| {
        const t = tris[item.tri_idx];
        fillTriangleDithered(
            fb,
            screen_verts[t.a].?,
            screen_verts[t.b].?,
            screen_verts[t.c].?,
            item.col,
            dither_scale,
        );
    }
}
