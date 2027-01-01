//! Native Zig 0.18 coverage-guided fuzz tests (`std.testing.fuzz` + `std.testing.Smith`)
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
        try std.testing.expect(w >= 64 and w <= pw.config.max_w);
        try std.testing.expect(h >= 64 and h <= pw.config.max_h);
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
        try std.testing.expectEqual(@as(u32, 5), stats.mem_pages);
        try std.testing.expectEqual(@as(u32, 6), stats.export_count);
        try std.testing.expectEqual(@as(i32, 16 * 1024), stats.stack_ptr);
        try std.testing.expect(stats.min_data_offset >= stats.stack_ptr);
    } else |_| {}

    const sample_wasm = wasm_data[0..@min(wasm_data.len, 256)];
    const fuzz_year = smith.value(u16);

    if (pkg.page.renderHtml(alloc, sample_wasm, fuzz_year)) |html| {
        defer alloc.free(html);
        try std.testing.expect(fuzz_year >= pkg.year.min_year and fuzz_year <= pkg.year.max_year);
        try std.testing.expect(std.mem.startsWith(u8, html, "<!doctype html>\n"));
        try std.testing.expect(std.mem.endsWith(u8, html, "</html>\n"));
        var year_tag_buf: [26]u8 = undefined;
        const year_tag = std.fmt.bufPrint(&year_tag_buf, "<time id=\"y\">{d}</time>", .{fuzz_year}) catch unreachable;
        try std.testing.expect(std.mem.find(u8, html, year_tag) != null);
    } else |err| {
        try std.testing.expectEqual(error.YearOutOfRange, err);
    }

    const fuzz_epoch = smith.value(i64);
    if (pkg.year.utcYearFromEpochSeconds(fuzz_epoch)) |yr| {
        try std.testing.expect(yr >= 1970 and yr <= pkg.year.max_year);
    } else |_| {}
}

test "fuzz wasm ABI auditor and HTML packager" {
    try std.testing.fuzz({}, fuzzWasmAuditorAndPackager, .{});
}
