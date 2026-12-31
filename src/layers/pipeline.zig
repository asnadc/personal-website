//! Composable comptime-unrolled 11-layer Painter's Algorithm rendering pipeline.

const fb_mod = @import("../fb.zig");
const scene = @import("../scene.zig");
pub const sky = @import("sky.zig");
pub const terrain = @import("terrain.zig");
pub const urban = @import("urban.zig");
pub const entities = @import("entities.zig");

pub const LayerFn = *const fn (*const scene.FrameCtx, *fb_mod.Framebuffer) void;

/// Declarative back-to-front layer order — unrolled at comptime (zero indirect calls / zero Wasm Table).
pub const journey_layers = [_]LayerFn{
    sky.drawSky,
    sky.drawStars,
    sky.drawAurora,
    sky.drawSunsetSun,
    sky.drawClouds,
    terrain.drawMountains,
    entities.drawBirds,
    terrain.drawGround,
    urban.drawUrbanBlocks,
    entities.drawSnow,
    entities.drawVehicle,
};

/// Render all 11 procedural layers back-to-front.
pub fn renderJourney(c: *const scene.FrameCtx, fb: *fb_mod.Framebuffer) void {
    inline for (journey_layers) |draw_layer| {
        draw_layer(c, fb);
    }
}
