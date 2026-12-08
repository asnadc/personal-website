//! Biome cycle blending and immutable per-frame rendering context.

use crate::fb::{BASE_GROUND_H, BASE_H, BASE_HORIZON, BASE_W};
use crate::math::{clamp_f, fast_sin, smoothstep, wrap_f};

pub const NUM_STARS: usize = 150;
pub const NUM_BLOCK_ROWS: i32 = 15;
pub const NUM_BIRDS: usize = 7;
pub const NUM_SNOW: usize = 72;
pub const NUM_CLOUDS: usize = 8;

pub const CYCLE_LEN: f32 = 45.0;
pub const TRAVEL_SPEED: f32 = 3.8;
pub const BLOCK_SPACING: f32 = 2.45;
pub const DEPTH_BASE: f32 = 26.0;
pub const GROUND_X_SCALE: f32 = 0.042;
pub const BLOCK_X_SCALE: f32 = 1.0 / (DEPTH_BASE * GROUND_X_SCALE);

/// Smooth periodic biome weights summing to `1.0`: Valley -> Coast -> Alpine.
#[derive(Copy, Clone, Debug, PartialEq)]
pub struct BiomeWeights {
    pub valley: f32,
    pub coast: f32,
    pub alpine: f32,
}

impl BiomeWeights {
    #[inline]
    pub fn at(mut t: f32) -> Self {
        if t < 0.0 {
            t = 0.0;
        }
        let ct = wrap_f(t, CYCLE_LEN);

        let to_coast = smoothstep(11.0, 15.0, ct);
        let to_alp = smoothstep(26.0, 30.0, ct);
        let to_val = smoothstep(41.0, 45.0, ct);

        let coast = to_coast * (1.0 - to_alp);
        let alpine = to_alp * (1.0 - to_val);
        // Clamp away -1 ULP rounding noise (e.g. -2.98e-8) during coast -> alpine.
        let valley = (1.0 - coast - alpine).max(0.0);

        Self {
            valley,
            coast,
            alpine,
        }
    }

    #[inline]
    pub const fn mix(self, val: f32, coast: f32, alp: f32) -> f32 {
        self.valley * val + self.coast * coast + self.alpine * alp
    }
}

/// Immutable per-frame shared rendering parameters.
#[derive(Copy, Clone, Debug)]
pub struct FrameCtx {
    pub w: i32,
    pub h: i32,
    pub horizon: i32,
    pub ground_h: f32,
    pub w_scale: f32,
    pub sky_scale: f32,
    pub cam_scale: f32,
    pub t: f32,
    pub journey_t: f32,
    pub steer: f32,
    pub throttle: f32,
    pub ship_enter: f32,
    pub world_vis: f32,
    pub birds_vis: f32,
    pub weights: BiomeWeights,
    pub curve: f32,
    pub curve_drift: f32,
    pub sun_x: f32,
    pub fog_r: i32,
    pub fog_g: i32,
    pub fog_b: i32,
}

impl FrameCtx {
    pub fn new(w: i32, h: i32, t: f32, jt: f32, steer: f32, throttle: f32) -> Self {
        let horizon = (h * BASE_HORIZON + BASE_H / 2) / BASE_H;
        let ground_h = (h - horizon) as f32;
        let w_scale = w as f32 / BASE_W as f32;
        let sky_scale = horizon as f32 / BASE_HORIZON as f32;
        let cam_scale = (ground_h / BASE_GROUND_H) / w_scale;

        let steer = clamp_f(steer, -1.0, 1.0);
        let throttle = clamp_f(throttle, -1.0, 1.0);
        let ship_enter = smoothstep(0.0, 1.3, t);
        let world_vis = smoothstep(0.0, 3.0, t);
        let birds_vis = smoothstep(2.5, 5.5, t);

        let weights = BiomeWeights::at(jt);

        let curve = world_vis * (fast_sin(jt * 0.24) + fast_sin(jt * 0.11 + 1.1) * 0.55);
        let curve_drift = world_vis * (fast_sin(jt * 0.11) * 2.4 + steer * 0.45);
        let sun_x = w as f32 * 0.7375 - curve_drift * 5.0 * w_scale;

        let fog_r = weights.mix(8.0, 54.0, 14.0) as i32;
        let fog_g = weights.mix(46.0, 34.0, 52.0) as i32;
        let fog_b = weights.mix(76.0, 68.0, 86.0) as i32;

        Self {
            w,
            h,
            horizon,
            ground_h,
            w_scale,
            sky_scale,
            cam_scale,
            t,
            journey_t: jt,
            steer,
            throttle,
            ship_enter,
            world_vis,
            birds_vis,
            weights,
            curve,
            curve_drift,
            sun_x,
            fog_r,
            fog_g,
            fog_b,
        }
    }

    #[inline]
    pub const fn scene_mix(&self, val: f32, coast: f32, alp: f32) -> f32 {
        self.weights.mix(val, coast, alp)
    }

    #[inline]
    pub const fn road_center_x(&self, inv_y: f32) -> f32 {
        (self.w / 2) as f32 + self.curve * inv_y * inv_y * (56.0 * self.w_scale)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn biome_weights_partition_of_unity() {
        for step in -5..=100 {
            let t = step as f32 * 0.9;
            let w = BiomeWeights::at(t);
            let sum = w.valley + w.coast + w.alpine;
            assert!((sum - 1.0).abs() < 1e-6, "weights sum={sum} at t={t}");
            assert!(w.valley >= 0.0 && w.coast >= 0.0 && w.alpine >= 0.0);
        }
        assert_eq!(BiomeWeights::at(-10.0), BiomeWeights::at(0.0));
    }

    #[test]
    fn frame_ctx_matches_c99_oracle_bits() {
        let valley = FrameCtx::new(320, 180, 8.0, 8.0, 0.0, 0.0);
        assert_eq!(valley.horizon, 104);
        assert_eq!(valley.ground_h.to_bits(), 0x4298_0000);
        assert_eq!(valley.w_scale.to_bits(), 0x3f80_0000);
        assert_eq!(valley.sky_scale.to_bits(), 0x3f80_0000);
        assert_eq!(valley.cam_scale.to_bits(), 0x3f80_0000);
        assert_eq!(valley.weights.valley.to_bits(), 0x3f80_0000);
        assert_eq!(valley.curve.to_bits(), 0x3fb8_f0fc);
        assert_eq!(valley.curve_drift.to_bits(), 0x3fed_0123);
        assert_eq!(valley.sun_x.to_bits(), 0x4362_bdf5);
        assert_eq!((valley.fog_r, valley.fog_g, valley.fog_b), (8, 46, 76));

        let trans = FrameCtx::new(320, 180, 13.0, 13.0, 0.2, 0.0);
        assert_eq!(trans.weights.valley.to_bits(), 0x3f00_0000);
        assert_eq!(trans.weights.coast.to_bits(), 0x3f00_0000);
        assert_eq!(trans.curve.to_bits(), 0x3eac_b28a);
        assert_eq!(trans.curve_drift.to_bits(), 0x401d_d9ba);
        assert_eq!(trans.sun_x.to_bits(), 0x435f_aafe);
        assert_eq!((trans.fog_r, trans.fog_g, trans.fog_b), (31, 40, 72));

        let portrait = FrameCtx::new(162, 352, 20.0, 20.0, 0.3, 0.4);
        assert_eq!(portrait.horizon, 203);
        assert_eq!(portrait.ground_h.to_bits(), 0x4315_0000);
        assert_eq!(portrait.w_scale.to_bits(), 0x3f01_999a);
        assert_eq!(portrait.sky_scale.to_bits(), 0x3ff9_d89e);
        assert_eq!(portrait.cam_scale.to_bits(), 0x4077_d968);
        assert_eq!(portrait.weights.coast.to_bits(), 0x3f80_0000);
        assert_eq!(portrait.curve.to_bits(), 0xbf8a_8afa);
        assert_eq!(portrait.curve_drift.to_bits(), 0x4004_f073);
        assert_eq!(portrait.sun_x.to_bits(), 0x42e4_6f2e);
        assert_eq!(
            (portrait.fog_r, portrait.fog_g, portrait.fog_b),
            (54, 34, 68)
        );
    }
}
