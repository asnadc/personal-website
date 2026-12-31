//! Self-contained procedural engine with zero global state and decoupled .bss
//! framebuffer storage (valid 320x180 dimensions from birth).

const config = @import("config.zig");
const fb_mod = @import("fb.zig");
const input = @import("input.zig");
const pipeline = @import("layers/pipeline.zig");
const scene = @import("scene.zig");

pub fn tickEngine(fb: *fb_mod.Framebuffer, sim: *input.SimState, dt: f32) i32 {
    if (!sim.advance(dt)) return 0;
    const ctx = scene.FrameCtx.make(
        fb.width(),
        fb.height(),
        sim.elapsed,
        sim.journey_t,
        sim.steer,
        sim.throttle,
    );
    pipeline.renderJourney(&ctx, fb);
    return 1;
}

pub const Engine = struct {
    fb: fb_mod.Framebuffer,
    sim: input.SimState = .{},

    pub inline fn init(storage: *[config.max_pixels]u32) Engine {
        return .{ .fb = fb_mod.Framebuffer.init(storage) };
    }

    pub inline fn fbPtr(self: *Engine) [*]u32 {
        return self.fb.dataPtr();
    }

    pub fn resize(self: *Engine, vw: i32, vh: i32) u32 {
        const res = self.fb.resize(vw, vh);
        if (res.changed) {
            self.sim.markDirty();
        }
        return res.packed_dims;
    }

    pub inline fn onPtr(self: *Engine, kind: i32, id: i32, x: f32, y: f32, vw: f32, vh: f32) void {
        self.sim.onPtr(kind, id, x, y, vw, vh);
    }

    pub inline fn onKey(self: *Engine, dir: i32, down: i32) void {
        self.sim.onKey(dir, down);
    }

    pub inline fn tick(self: *Engine, dt: f32) i32 {
        return tickEngine(&self.fb, &self.sim, dt);
    }
};

/// Convenience owner for host tests / multiple isolated engine instances.
/// Call `initInPlace()` after placement to bind `engine` to `storage` without
/// creating a self-referential pointer on value return.
pub const OwnedEngine = struct {
    storage: fb_mod.FramebufferStorage = .{},
    engine: Engine = undefined,

    pub fn initInPlace(self: *OwnedEngine) void {
        self.engine = Engine.init(&self.storage.pixels);
    }
};
