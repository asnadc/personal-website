//! Periodic biome blending (Valley -> Coast -> Alpine) and immutable
//! per-frame rendering context.

const std = @import("std");
const color = @import("color.zig");
const config = @import("config.zig");
const math = @import("math.zig");

pub const BiomeWeights = struct {
    valley: f32 = 0.0,
    coast: f32 = 0.0,
    alpine: f32 = 0.0,

    pub fn at(t_in: f32) BiomeWeights {
        const t: f32 = if (t_in < 0.0) 0.0 else t_in;
        const ct = math.wrapF(t, config.cycle_len);

        const to_coast = math.smoothstep(11.0, 15.0, ct);
        const to_alp = math.smoothstep(26.0, 30.0, ct);
        const to_val = math.smoothstep(41.0, 45.0, ct);

        const c = to_coast * (1.0 - to_alp);
        const a = to_alp * (1.0 - to_val);
        // Clamp away -1 ULP rounding noise during coast -> alpine.
        const v = math.maxF(1.0 - c - a, 0.0);

        return .{ .valley = v, .coast = c, .alpine = a };
    }

    pub inline fn mix(self: BiomeWeights, val: f32, cst: f32, alp: f32) f32 {
        return self.valley * val + self.coast * cst + self.alpine * alp;
    }

    pub inline fn mixColor(self: BiomeWeights, val: color.ColorF, cst: color.ColorF, alp: color.ColorF) color.ColorF {
        return .{
            .r = self.mix(val.r, cst.r, alp.r),
            .g = self.mix(val.g, cst.g, alp.g),
            .b = self.mix(val.b, cst.b, alp.b),
        };
    }

    pub fn eql(self: BiomeWeights, other: BiomeWeights) bool {
        return self.valley == other.valley and self.coast == other.coast and self.alpine == other.alpine;
    }
};

pub const FrameCtx = struct {
    w: i32,
    h: i32,
    horizon: i32,
    ground_h: f32,
    w_scale: f32,
    sky_scale: f32,
    cam_scale: f32,
    t: f32,
    journey_t: f32,
    steer: f32,
    throttle: f32,
    ship_enter: f32,
    world_vis: f32,
    birds_vis: f32,
    weights: BiomeWeights,
    curve: f32,
    curve_drift: f32,
    sun_x: f32,
    fog: color.Rgb,

    pub fn make(w: i32, h: i32, t: f32, jt: f32, steer: f32, throttle: f32) FrameCtx {
        std.debug.assert(w >= config.min_dim and h >= config.min_dim and w <= config.max_w and h <= config.max_h);

        const horizon: i32 = @divTrunc(h * config.base_horizon + @divTrunc(config.base_h, 2), config.base_h);
        const ground_h: f32 = @floatFromInt(h - horizon);
        const w_scale: f32 = @as(f32, @floatFromInt(w)) / @as(f32, @floatFromInt(config.base_w));
        const sky_scale: f32 = @as(f32, @floatFromInt(horizon)) / @as(f32, @floatFromInt(config.base_horizon));
        const cam_scale: f32 = (ground_h / config.base_ground_h) / w_scale;

        const clamped_steer = math.clampF(steer, -1.0, 1.0);
        const clamped_thr = math.clampF(throttle, -1.0, 1.0);
        const ship_enter = math.smoothstep(0.0, 1.3, t);
        const world_vis = math.smoothstep(0.0, 3.0, t);
        const birds_vis = math.smoothstep(2.5, 5.5, t);

        const weights = BiomeWeights.at(jt);

        const curve = world_vis * (math.fastSin(jt * 0.24) + math.fastSin(jt * 0.11 + 1.1) * 0.55);
        const curve_drift = world_vis * (math.fastSin(jt * 0.11) * 2.4 + clamped_steer * 0.45);
        const sun_x = @as(f32, @floatFromInt(w)) * 0.7375 - curve_drift * 5.0 * w_scale;

        const fog: color.Rgb = .{
            .r = @intFromFloat(weights.mix(8.0, 54.0, 14.0)),
            .g = @intFromFloat(weights.mix(46.0, 34.0, 52.0)),
            .b = @intFromFloat(weights.mix(76.0, 68.0, 86.0)),
        };

        return .{
            .w = w,
            .h = h,
            .horizon = horizon,
            .ground_h = ground_h,
            .w_scale = w_scale,
            .sky_scale = sky_scale,
            .cam_scale = cam_scale,
            .t = t,
            .journey_t = jt,
            .steer = clamped_steer,
            .throttle = clamped_thr,
            .ship_enter = ship_enter,
            .world_vis = world_vis,
            .birds_vis = birds_vis,
            .weights = weights,
            .curve = curve,
            .curve_drift = curve_drift,
            .sun_x = sun_x,
            .fog = fog,
        };
    }

    pub inline fn sceneMix(self: *const FrameCtx, val: f32, cst: f32, alp: f32) f32 {
        return self.weights.mix(val, cst, alp);
    }

    pub inline fn sceneMixColor(self: *const FrameCtx, val: color.ColorF, cst: color.ColorF, alp: color.ColorF) color.ColorF {
        return self.weights.mixColor(val, cst, alp);
    }

    pub fn roadCenterX(self: *const FrameCtx, inv_y: f32) f32 {
        return @as(f32, @floatFromInt(@divTrunc(self.w, 2))) + self.curve * inv_y * inv_y * (56.0 * self.w_scale);
    }
};
