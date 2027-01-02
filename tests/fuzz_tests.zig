//! Native Zig coverage-guided fuzz tests (`std.testing.fuzz` + `std.testing.Smith`)
//! for framebuffer resize, full engine input/rendering finiteness, and the Wasm ABI auditor/packager.
//!
//! Run smoke pass:
//!   zig build test
//! Run coverage-guided fuzzer (ReleaseSafe with runtime safety checks active):
//!   zig build fuzz --fuzz=50000

const std = @import("std");
const pw = @import("pw");
const pkg = @import("pkg");
const helpers = @import("helpers.zig");

fn fuzzResizeInvariants(_: void, smith: *std.testing.Smith) !void {
    var storage: pw.fb.FramebufferStorage = .{};
    var fb = pw.fb.Framebuffer.init(&storage.pixels);

    var steps: usize = 0;
    while (steps < 16) : (steps += 1) {
        const vw = smith.value(i32);
        const vh = smith.value(i32);
        const res = fb.resize(vw, vh);

        const w = fb.width();
        const h = fb.height();
        try std.testing.expect(w >= pw.config.min_dim and w <= pw.config.max_w);
        try std.testing.expect(h >= pw.config.min_dim and h <= pw.config.max_h);
        try std.testing.expect(@as(usize, @intCast(w)) * @as(usize, @intCast(h)) <= pw.config.max_pixels);
        try std.testing.expectEqual(res.packed_dims, fb.packedDims());
        try std.testing.expectEqual(@as(u32, @intCast(w)), res.packed_dims >> 16);
        try std.testing.expectEqual(@as(u32, @intCast(h)), res.packed_dims & 0xFFFF);
        try std.testing.expectEqual(@as(usize, @intCast(w)) * @as(usize, @intCast(h)), fb.pixels().len);

        if (smith.eos()) break;
    }
}

test "fuzz framebuffer resize invariants" {
    try std.testing.fuzz({}, fuzzResizeInvariants, .{});
}

fn fuzzEngineInputAndRender(_: void, smith: *std.testing.Smith) !void {
    var owned: pw.engine.OwnedEngine = .{};
    owned.initInPlace();
    const eng = &owned.engine;

    const Op = enum {
        resize,
        ptr,
        key,
        advance_only,
        render_tick,
    };

    var rendered_frames: usize = 0;
    var steps: usize = 0;
    while (steps < 12) : (steps += 1) {
        switch (smith.value(Op)) {
            .resize => {
                _ = eng.resize(smith.value(i32), smith.value(i32));
            },
            .ptr => {
                const kind = smith.value(i32);
                const id = smith.value(i32);
                // Bit-cast arbitrary u32 patterns to hit NaN, +/-Inf, subnormals, and extreme magnitudes.
                const x: f32 = @bitCast(smith.value(u32));
                const y: f32 = @bitCast(smith.value(u32));
                const vw: f32 = @bitCast(smith.value(u32));
                const vh: f32 = @bitCast(smith.value(u32));
                eng.onPtr(kind, id, x, y, vw, vh);
            },
            .key => {
                eng.onKey(smith.value(i32), smith.value(i32));
            },
            .advance_only => {
                const dt: f32 = @bitCast(smith.value(u32));
                _ = eng.sim.advance(dt);
            },
            .render_tick => {
                // Cap full 11-layer renders per fuzz input to keep throughput high.
                const dt: f32 = @bitCast(smith.value(u32));
                if (rendered_frames < 2) {
                    const drew = eng.tick(dt);
                    try std.testing.expect(drew == 0 or drew == 1);
                    if (drew == 1) rendered_frames += 1;
                } else {
                    _ = eng.sim.advance(dt);
                }
            },
        }

        // Simulation state must remain finite and bounded after every operation.
        try std.testing.expectEqual(@as(usize, 11), try helpers.auditFiniteFloats(eng.sim));
        try std.testing.expect(eng.sim.steer >= -1.0 and eng.sim.steer <= 1.0);
        try std.testing.expect(eng.sim.throttle >= -1.0 and eng.sim.throttle <= 1.0);
        try std.testing.expect(eng.sim.elapsed >= 0.0 and eng.sim.journey_t >= 0.0);

        if (smith.eos()) break;
    }

    // Always verify at least one FrameCtx derivation remains 100% finite.
    const ctx = pw.scene.FrameCtx.make(
        eng.fb.width(),
        eng.fb.height(),
        eng.sim.elapsed,
        eng.sim.journey_t,
        eng.sim.steer,
        eng.sim.throttle,
    );
    try std.testing.expectEqual(@as(usize, 17), try helpers.auditFiniteFloats(ctx));
}

test "fuzz engine input state and render finiteness" {
    try std.testing.fuzz({}, fuzzEngineInputAndRender, .{});
}

fn fuzzWasmAuditorAndPackager(_: void, smith: *std.testing.Smith) !void {
    const alloc = std.testing.allocator;

    var wasm_buf: [2048]u8 = undefined;
    const wasm_data = wasm_buf[0..smith.slice(&wasm_buf)];

    if (pkg.auditWasm(wasm_data)) |stats| {
        try std.testing.expectEqual(wasm_data.len, stats.total_bytes);
        try std.testing.expectEqual(pkg.expected_mem_pages, stats.mem_pages);
        try std.testing.expectEqual(@as(u32, pkg.expected_exports.len), stats.export_count);
        try std.testing.expectEqual(pkg.expected_stack_size, stats.stack_ptr);
        if (stats.min_data_offset) |min_off| {
            try std.testing.expect(min_off >= stats.stack_ptr);
        }
    } else |_| {}

    const sample_wasm = wasm_data[0..@min(wasm_data.len, 256)];
    const html = try pkg.page.renderHtml(alloc, sample_wasm);
    defer alloc.free(html);
    try std.testing.expect(std.mem.startsWith(u8, html, "<!doctype html>\n"));
    try std.testing.expect(std.mem.endsWith(u8, html, "</html>\n"));
    try std.testing.expect(std.mem.find(u8, html, "<time id=\"y\"></time>") != null);
}

test "fuzz wasm ABI auditor and HTML packager" {
    try std.testing.fuzz({}, fuzzWasmAuditorAndPackager, .{});
}

fn fuzzGfx3dRasterAndMesh(_: void, smith: *std.testing.Smith) !void {
    const g3d = pw.gfx3d;
    var storage: pw.fb.FramebufferStorage = .{};
    var fb = pw.fb.Framebuffer.init(&storage.pixels);

    // Fuzz raw triangle rasterization with arbitrary bit-cast floats
    const p0: g3d.ScreenPoint = .{
        .x = @bitCast(smith.value(u32)),
        .y = @bitCast(smith.value(u32)),
        .z = @bitCast(smith.value(u32)),
    };
    const p1: g3d.ScreenPoint = .{
        .x = @bitCast(smith.value(u32)),
        .y = @bitCast(smith.value(u32)),
        .z = @bitCast(smith.value(u32)),
    };
    const p2: g3d.ScreenPoint = .{
        .x = @bitCast(smith.value(u32)),
        .y = @bitCast(smith.value(u32)),
        .z = @bitCast(smith.value(u32)),
    };
    const col: pw.color.ColorF = .{
        .r = @bitCast(smith.value(u32)),
        .g = @bitCast(smith.value(u32)),
        .b = @bitCast(smith.value(u32)),
    };
    g3d.fillTriangleDithered(&fb, p0, p1, p2, col, smith.value(i32));

    // Fuzz full 3D rotation, projection, shading, and mesh rendering
    const rot = g3d.Mat3.fromEuler(
        @bitCast(smith.value(u32)),
        @bitCast(smith.value(u32)),
        @bitCast(smith.value(u32)),
    );
    try std.testing.expectEqual(@as(usize, 9), try helpers.auditFiniteFloats(rot));

    const cam: g3d.Camera = .{
        .origin_x = @floatFromInt(@divTrunc(fb.width(), 2)),
        .origin_y = @floatFromInt(@divTrunc(fb.height(), 2)),
        .focal = @bitCast(smith.value(u32)),
        .near_z = @bitCast(smith.value(u32)),
    };
    const pos: g3d.Vec3 = .{
        .x = @bitCast(smith.value(u32)),
        .y = @bitCast(smith.value(u32)),
        .z = @bitCast(smith.value(u32)),
    };
    const scale_val: f32 = @bitCast(smith.value(u32));

    const verts = [_]g3d.Vec3{
        .{ .x = 0.0, .y = 0.8, .z = 1.0 },
        .{ .x = 1.0, .y = -0.3, .z = -0.8 },
        .{ .x = -1.0, .y = -0.3, .z = -0.8 },
        .{ .x = 0.0, .y = -0.4, .z = 0.4 },
    };
    const tris = [_]g3d.Tri{
        .{ .a = 0, .b = 1, .c = 2, .mat = 0 },
        .{ .a = 0, .b = 3, .c = 1, .mat = 1 },
        .{ .a = 0, .b = 2, .c = 3, .mat = 1 },
    };
    const mats = [_]g3d.Material{
        .{ .base = .{ .r = 120, .g = 180, .b = 240 }, .spec = 180, .shininess_pow2 = 3 },
        .{ .base = .{ .r = 200, .g = 90, .b = 60 }, .spec = 64, .emissive = 40, .double_sided = true },
    };
    const rig: g3d.LightRig = .{
        .key_dir = .{ .x = 0.4, .y = 0.8, .z = -0.4 },
        .key_color = .{ .r = 1.0, .g = 0.9, .b = 0.8 },
        .sky_color = .{ .r = 0.3, .g = 0.4, .b = 0.6 },
        .ground_color = .{ .r = 0.1, .g = 0.15, .b = 0.2 },
        .rim_color = .{ .r = 30.0, .g = 70.0, .b = 110.0 },
        .thruster_pos = pos,
        .thruster_color = .{ .r = 0.2, .g = 0.7, .b = 1.0 },
    };

    g3d.renderMesh(8, 8, &fb, &cam, &rot, pos, scale_val, &verts, &tris, &mats, &rig, 2);
}

test "fuzz gfx3d triangle rasterizer and mesh pipeline" {
    try std.testing.fuzz({}, fuzzGfx3dRasterAndMesh, .{});
}
