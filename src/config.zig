//! Freestanding-safe core configuration and compile-time invariants
//! for the asnadc.com procedural Wasm engine.

const builtin = @import("builtin");

comptime {
    if (builtin.target.cpu.arch.endian() != .little) {
        @compileError("Canvas ImageData ABGR pixel layout requires little-endian byte order");
    }
    if (@sizeOf(f32) != 4 or @sizeOf(u32) != 4) {
        @compileError("IEEE-754 32-bit float and 32-bit pixel words are required");
    }
    if (min_dim <= 0 or min_dim > base_w or min_dim > base_h or base_w > max_w or base_h > max_h) {
        @compileError("Framebuffer dimension bounds are inconsistent");
    }
}

/// Framebuffer baseline & adaptive portrait limits (matching JS bridge contract).
pub const base_w: i32 = 320;
pub const base_h: i32 = 180;
pub const base_horizon: i32 = 104;
pub const base_ground_h: f32 = @floatFromInt(base_h - base_horizon);
pub const base_pixels: i32 = base_w * base_h;

pub const min_dim: i32 = 64;
pub const max_w: i32 = 320;
pub const max_h: i32 = 420;
pub const max_pixels: usize = 65_536;

/// Scene & procedural world constants.
pub const num_stars: i32 = 150;
pub const num_block_rows: i32 = 15;
pub const num_birds: i32 = 7;
pub const num_snow: i32 = 72;
pub const num_clouds: i32 = 8;

pub const pi: f32 = 3.14159265358979323846;
pub const tau: f32 = 6.28318530717958647692;
pub const frac_pi_2: f32 = 1.57079632679489661923;

pub const cycle_len: f32 = 45.0;
pub const travel_speed: f32 = 3.8;
pub const block_spacing: f32 = 2.45;
pub const depth_base: f32 = 26.0;
pub const ground_x_scale: f32 = 0.042;
pub const block_x_scale: f32 = 1.0 / (depth_base * ground_x_scale);
