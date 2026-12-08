//! Persistent simulation clock, frame pacing, pointer drag, and keyboard physics.
//!
//! All fields initialize to zero so `SimState` sits entirely in `.bss`.

use crate::math::clamp_f;

pub const MIN_FRAME_DT: f32 = 0.014;
const TIME_WRAP_THRESHOLD: f32 = 45_045.0;
const TIME_WRAP_SPAN: f32 = 45_000.0;

pub struct SimState {
    pub elapsed: f32,
    pub journey_t: f32,
    frame_accum: f32,
    has_rendered: bool,
    pub steer: f32,
    target_steer: f32,
    pub throttle: f32,
    target_throttle: f32,
    key_left: bool,
    key_right: bool,
    key_up: bool,
    key_down: bool,
    drag_active: bool,
    drag_id: i32,
    drag_start_x: f32,
    drag_start_y: f32,
    drag_start_steer: f32,
    drag_start_throttle: f32,
}

impl Default for SimState {
    fn default() -> Self {
        Self::new()
    }
}

impl SimState {
    pub const fn new() -> Self {
        Self {
            elapsed: 0.0,
            journey_t: 0.0,
            frame_accum: 0.0,
            has_rendered: false,
            steer: 0.0,
            target_steer: 0.0,
            throttle: 0.0,
            target_throttle: 0.0,
            key_left: false,
            key_right: false,
            key_up: false,
            key_down: false,
            drag_active: false,
            drag_id: 0,
            drag_start_x: 0.0,
            drag_start_y: 0.0,
            drag_start_steer: 0.0,
            drag_start_throttle: 0.0,
        }
    }

    #[inline]
    pub fn mark_dirty(&mut self) {
        self.has_rendered = false;
    }

    pub fn on_ptr(&mut self, kind: i32, id: i32, x: f32, y: f32, vw: f32, vh: f32) {
        if kind == 0 {
            if !self.drag_active && !x.is_nan() && !y.is_nan() {
                self.drag_active = true;
                self.drag_id = id;
                self.drag_start_x = x;
                self.drag_start_y = y;
                self.drag_start_steer = self.steer;
                self.drag_start_throttle = self.throttle;
            }
        } else if kind == 1 {
            if self.drag_active && self.drag_id == id && !x.is_nan() && !y.is_nan() {
                let span_x = ((if vw > 0.0 { vw } else { 320.0 }) * 0.45).max(120.0);
                self.target_steer = clamp_f(
                    self.drag_start_steer + (x - self.drag_start_x) / span_x,
                    -1.0,
                    1.0,
                );

                // Drag up accelerates (+1), drag down decelerates (-1), with vertical deadzone.
                let dy = self.drag_start_y - y;
                let eff_dy = if dy > 12.0 {
                    dy - 12.0
                } else if dy < -12.0 {
                    dy + 12.0
                } else {
                    0.0
                };
                let span_y = ((if vh > 0.0 { vh } else { 180.0 }) * 0.35).max(90.0);
                self.target_throttle =
                    clamp_f(self.drag_start_throttle + eff_dy / span_y, -1.0, 1.0);
            }
        } else if self.drag_active && self.drag_id == id {
            self.drag_active = false;
            if !self.key_left && !self.key_right {
                self.target_steer = 0.0;
            }
            if !self.key_up && !self.key_down {
                self.target_throttle = 0.0;
            }
        }
    }

    pub fn on_key(&mut self, dir: i32, down: i32) {
        match dir {
            -1 => self.key_left = down != 0,
            1 => self.key_right = down != 0,
            2 => self.key_up = down != 0,
            -2 => self.key_down = down != 0,
            _ => {
                self.key_left = false;
                self.key_right = false;
                self.key_up = false;
                self.key_down = false;
                self.drag_active = false;
                self.target_steer = 0.0;
                self.target_throttle = 0.0;
            }
        }
    }

    /// Advance simulation clocks and smoothed controls.
    /// Returns `true` when a new frame should be rendered (<= 60 Hz pacing).
    pub fn advance(&mut self, mut dt: f32) -> bool {
        if dt <= 0.0 || dt.is_nan() {
            dt = 0.0;
        }
        dt = dt.min(0.1);

        // Pace rendering to <= 60 Hz on 90/120 Hz mobile displays while keeping 60 Hz native.
        self.frame_accum += dt;
        if self.has_rendered && self.frame_accum < MIN_FRAME_DT {
            return false;
        }
        let step = self.frame_accum.min(0.1);
        self.frame_accum = 0.0;
        self.has_rendered = true;

        self.elapsed += step;
        if self.elapsed > TIME_WRAP_THRESHOLD {
            self.elapsed -= TIME_WRAP_SPAN;
        }

        let key_dir = i32::from(self.key_right) - i32::from(self.key_left);
        if key_dir != 0 {
            self.target_steer = clamp_f(self.target_steer + key_dir as f32 * step * 1.6, -1.0, 1.0);
        } else if !self.drag_active {
            self.target_steer = 0.0;
        }

        let thr_dir = i32::from(self.key_up) - i32::from(self.key_down);
        if thr_dir != 0 {
            self.target_throttle = clamp_f(
                self.target_throttle + thr_dir as f32 * step * 1.8,
                -1.0,
                1.0,
            );
        } else if !self.drag_active {
            self.target_throttle = 0.0;
        }

        let k = (step * 4.5).min(1.0);
        self.steer += (self.target_steer - self.steer) * k;
        if self.target_steer == 0.0 && self.steer.abs() < 0.0005 {
            self.steer = 0.0;
        }

        let tk_rate = if self.target_throttle == 0.0 {
            2.8
        } else {
            4.5
        };
        let tk = (step * tk_rate).min(1.0);
        self.throttle += (self.target_throttle - self.throttle) * tk;
        if self.target_throttle == 0.0 && self.throttle.abs() < 0.0005 {
            self.throttle = 0.0;
        }

        // Integrate spatial journey time smoothly so scenes and blocks stay synchronized.
        let speed_mult = if self.throttle >= 0.0 {
            1.0 + self.throttle * 0.90
        } else {
            1.0 + self.throttle * 0.55
        };
        self.journey_t += step * speed_mult;
        if self.journey_t > TIME_WRAP_THRESHOLD {
            self.journey_t -= TIME_WRAP_SPAN;
        }

        true
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn simulation_sequence_matches_c99_oracle_bits() {
        let mut sim = SimState::new();
        let mut rendered = 0;

        sim.on_key(1, 1);
        sim.on_key(2, 1);
        for _ in 0..60 {
            if sim.advance(0.016) {
                rendered += 1;
            }
        }
        sim.on_key(1, 0);
        sim.on_key(2, 0);

        sim.on_ptr(0, 7, 500.0, 400.0, 1920.0, 1080.0);
        sim.on_ptr(1, 7, 300.0, 520.0, 1920.0, 1080.0);
        for _ in 0..60 {
            if sim.advance(0.016) {
                rendered += 1;
            }
        }
        sim.on_ptr(2, 7, 0.0, 0.0, 0.0, 0.0);

        for _ in 0..30 {
            if sim.advance(0.008) {
                rendered += 1;
            }
        }

        assert_eq!(rendered, 135);
        assert_eq!(sim.elapsed.to_bits(), 0x400a_3d77);
        assert_eq!(sim.journey_t.to_bits(), 0x4055_36a6);
        assert_eq!(sim.steer.to_bits(), 0x3e6b_9f6c);
        assert_eq!(sim.throttle.to_bits(), 0x3eab_5680);
    }

    #[test]
    fn input_edge_cases_and_pacing() {
        let mut sim = SimState::new();

        // NaN pointers are ignored.
        sim.on_ptr(0, 1, f32::NAN, 10.0, 320.0, 180.0);
        assert!(!sim.drag_active);

        // Vertical deadzone (+/-12 px) prevents unintended throttle changes.
        sim.on_ptr(0, 1, 100.0, 100.0, 320.0, 180.0);
        sim.on_ptr(1, 1, 150.0, 90.0, 320.0, 180.0);
        assert!(sim.target_steer > 0.0);
        assert_eq!(sim.target_throttle, 0.0);

        // Blur reset clears keys, drag, and targets.
        sim.on_key(1, 1);
        sim.on_key(0, 0);
        assert!(!sim.drag_active);
        assert_eq!(sim.target_steer, 0.0);
        assert_eq!(sim.target_throttle, 0.0);

        // First tick always renders even for small/NaN dt; second tick paces at 14ms.
        assert!(sim.advance(f32::NAN));
        assert!(!sim.advance(0.008));
        sim.mark_dirty();
        assert!(sim.advance(0.001));
    }
}
