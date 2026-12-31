//! Freestanding WebAssembly Core 1.0 entry point (5 C-ABI exports, zero imports).
//! Single module-private `g_fb` bound to decoupled `.bss` storage allows LLVM LTO
//! (GlobalOpt + IPSCCP) to eliminate the `fb` pointer argument across the renderer
//! and constant-fold `&g_storage.pixels` directly out of `.data`.

const std = @import("std");
const pw = @import("root.zig");

/// Minimal freestanding panic handler: traps without embedding panic formatting
/// strings or stack-trace machinery into the .wasm binary.
pub const panic = std.debug.FullPanic(minimalPanic);

fn minimalPanic(_: []const u8, _: ?usize) noreturn {
    @trap();
}

// Separate .bss allocations keep the 256 KiB pixel buffer and SimState at 0 bytes in .wasm.
var g_storage: pw.fb.FramebufferStorage = .{};
var g_sim: pw.input.SimState = .{};
var g_fb: pw.fb.Framebuffer = pw.fb.Framebuffer.init(&g_storage.pixels);

export fn get_fb() [*]u32 {
    return g_fb.dataPtr();
}

export fn resize(vw: i32, vh: i32) u32 {
    const res = g_fb.resize(vw, vh);
    if (res.changed) {
        g_sim.markDirty();
    }
    return res.packed_dims;
}

export fn on_ptr(kind: i32, id: i32, x: f32, y: f32, vw: f32, vh: f32) void {
    g_sim.onPtr(kind, id, x, y, vw, vh);
}

export fn on_key(dir: i32, down: i32) void {
    g_sim.onKey(dir, down);
}

export fn tick(dt: f32) i32 {
    return pw.engine.tickEngine(&g_fb, &g_sim, dt);
}
