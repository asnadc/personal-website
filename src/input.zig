//! Persistent simulation clock, frame pacing (<= 60 Hz), pointer drag,
//! and keyboard physics — immune to NaN / +/-INFINITY poisoning.

const config = @import("config.zig");
const math = @import("math.zig");

pub const min_frame_dt: f32 = 0.014;
pub const time_wrap_threshold: f32 = 45_045.0;
pub const time_wrap_span: f32 = 45_000.0;

pub const SimState = struct {
    elapsed: f32 = 0.0,
    journey_t: f32 = 0.0,
    frame_accum: f32 = 0.0,
    steer: f32 = 0.0,
    target_steer: f32 = 0.0,
    throttle: f32 = 0.0,
    target_throttle: f32 = 0.0,
    drag_start_x: f32 = 0.0,
    drag_start_y: f32 = 0.0,
    drag_start_steer: f32 = 0.0,
    drag_start_throttle: f32 = 0.0,
    drag_id: i32 = 0,
    has_rendered: bool = false,
    key_left: bool = false,
    key_right: bool = false,
    key_up: bool = false,
    key_down: bool = false,
    drag_active: bool = false,

    pub inline fn markDirty(self: *SimState) void {
        self.has_rendered = false;
    }

    pub fn onPtr(self: *SimState, kind: i32, id: i32, x: f32, y: f32, vw: f32, vh: f32) void {
        if (kind == 0) {
            if (!self.drag_active and math.isFinite(x) and math.isFinite(y)) {
                self.drag_active = true;
                self.drag_id = id;
                self.drag_start_x = x;
                self.drag_start_y = y;
                self.drag_start_steer = self.steer;
                self.drag_start_throttle = self.throttle;
            }
        } else if (kind == 1) {
            if (self.drag_active and self.drag_id == id and math.isFinite(x) and math.isFinite(y)) {
                const safe_vw: f32 = if (math.isFinite(vw) and vw > 0.0) vw else @as(f32, @floatFromInt(config.base_w));
                const span_x = math.maxF(safe_vw * 0.45, 120.0);
                self.target_steer = math.clampF(
                    self.drag_start_steer + (x - self.drag_start_x) / span_x,
                    -1.0,
                    1.0,
                );

                // Drag up accelerates (+1), drag down decelerates (-1), with +/-12 px deadzone.
                const dy = self.drag_start_y - y;
                const eff_dy: f32 = if (dy > 12.0)
                    dy - 12.0
                else if (dy < -12.0)
                    dy + 12.0
                else
                    0.0;
                const safe_vh: f32 = if (math.isFinite(vh) and vh > 0.0) vh else @as(f32, @floatFromInt(config.base_h));
                const span_y = math.maxF(safe_vh * 0.35, 90.0);
                self.target_throttle = math.clampF(
                    self.drag_start_throttle + eff_dy / span_y,
                    -1.0,
                    1.0,
                );
            }
        } else if (self.drag_active and self.drag_id == id) {
            self.drag_active = false;
            if (!self.key_left and !self.key_right) {
                self.target_steer = 0.0;
            }
            if (!self.key_up and !self.key_down) {
                self.target_throttle = 0.0;
            }
        }
    }

    pub fn onKey(self: *SimState, dir: i32, down: i32) void {
        switch (dir) {
            -1 => self.key_left = (down != 0),
            1 => self.key_right = (down != 0),
            2 => self.key_up = (down != 0),
            -2 => self.key_down = (down != 0),
            else => {
                self.key_left = false;
                self.key_right = false;
                self.key_up = false;
                self.key_down = false;
                self.drag_active = false;
                self.target_steer = 0.0;
                self.target_throttle = 0.0;
            },
        }
    }

    /// Advance simulation clocks and smoothed controls.
    /// Returns true when a new frame should be rendered (<= 60 Hz pacing).
    pub fn advance(self: *SimState, dt_in: f32) bool {
        var dt: f32 = if (!(dt_in > 0.0)) 0.0 else dt_in;
        dt = math.minF(dt, 0.1);

        self.frame_accum += dt;
        if (self.has_rendered and self.frame_accum < min_frame_dt) {
            return false;
        }
        const step = math.minF(self.frame_accum, 0.1);
        self.frame_accum = 0.0;
        self.has_rendered = true;

        self.elapsed += step;
        if (self.elapsed > time_wrap_threshold) {
            self.elapsed -= time_wrap_span;
        }

        const key_dir: i32 = @as(i32, @intFromBool(self.key_right)) - @as(i32, @intFromBool(self.key_left));
        if (key_dir != 0) {
            self.target_steer = math.clampF(
                self.target_steer + @as(f32, @floatFromInt(key_dir)) * step * 1.6,
                -1.0,
                1.0,
            );
        } else if (!self.drag_active) {
            self.target_steer = 0.0;
        }

        const thr_dir: i32 = @as(i32, @intFromBool(self.key_up)) - @as(i32, @intFromBool(self.key_down));
        if (thr_dir != 0) {
            self.target_throttle = math.clampF(
                self.target_throttle + @as(f32, @floatFromInt(thr_dir)) * step * 1.8,
                -1.0,
                1.0,
            );
        } else if (!self.drag_active) {
            self.target_throttle = 0.0;
        }

        const k = math.minF(step * 4.5, 1.0);
        self.steer += (self.target_steer - self.steer) * k;
        if (self.target_steer == 0.0 and math.absF(self.steer) < 0.0005) {
            self.steer = 0.0;
        }

        const tk_rate: f32 = if (self.target_throttle == 0.0) 2.8 else 4.5;
        const tk = math.minF(step * tk_rate, 1.0);
        self.throttle += (self.target_throttle - self.throttle) * tk;
        if (self.target_throttle == 0.0 and math.absF(self.throttle) < 0.0005) {
            self.throttle = 0.0;
        }

        const speed_mult: f32 = if (self.throttle >= 0.0)
            1.0 + self.throttle * 0.90
        else
            1.0 + self.throttle * 0.55;
        self.journey_t += step * speed_mult;
        if (self.journey_t > time_wrap_threshold) {
            self.journey_t -= time_wrap_span;
        }

        return true;
    }
};
