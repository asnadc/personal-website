//! Composable pure rendering layers (`(&FrameCtx, &mut Framebuffer)`).

pub mod entities;
pub mod sky;
pub mod terrain;

use crate::fb::Framebuffer;
use crate::scene::FrameCtx;

/// Render upper-hemisphere backdrop layers 1 through 7 in Painter's Algorithm order.
pub fn render_backdrop(c: &FrameCtx, fb: &mut Framebuffer) {
    sky::draw_sky(c, fb);
    sky::draw_stars(c, fb);
    sky::draw_aurora(c, fb);
    sky::draw_sunset_sun(c, fb);
    sky::draw_clouds(c, fb);
    terrain::draw_mountains(c, fb);
    entities::draw_birds(c, fb);
}

#[cfg(test)]
mod tests {
    use super::*;

    fn fnv1a_fb(pixels: &[u32]) -> u64 {
        let mut h: u64 = 14_695_981_039_346_656_037;
        for &v in pixels {
            for shift in [0u32, 8, 16, 24] {
                h ^= u64::from((v >> shift) & 0xFF);
                h = h.wrapping_mul(1_099_511_628_211);
            }
        }
        h
    }

    #[test]
    fn coast_layers_1_to_7_match_c99_oracle_step_by_step() {
        let mut fb = Framebuffer::new();
        fb.resize(1920, 1080);
        let c = FrameCtx::new(fb.width(), fb.height(), 20.0, 20.0, 0.0, 0.0);

        sky::draw_sky(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0xf40e_d8e1_eb1a_a7e5, "sky");

        sky::draw_stars(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0xef4a_d9ce_0fe4_0d69, "stars");

        sky::draw_aurora(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0xef4a_d9ce_0fe4_0d69, "aurora");

        sky::draw_sunset_sun(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0xa6ab_430a_bb56_3e4c, "sun");

        sky::draw_clouds(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0x541f_1b60_783d_e3c6, "clouds");

        terrain::draw_mountains(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0xffb0_55b6_45f9_7bcb, "mountains");

        entities::draw_birds(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0xb4f8_5411_dfc2_133c, "birds");
    }

    #[test]
    fn alpine_layers_1_to_7_match_c99_oracle_step_by_step() {
        let mut fb = Framebuffer::new();
        fb.resize(1920, 1080);
        let c = FrameCtx::new(fb.width(), fb.height(), 35.0, 35.0, 0.0, 0.0);

        sky::draw_sky(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0x5bea_8d54_6f2c_1e45, "sky");

        sky::draw_stars(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0x9920_bb0b_d3f5_992b, "stars");

        sky::draw_aurora(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0x208e_3a2d_7a9c_ef6a, "aurora");

        sky::draw_clouds(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0x2dfb_835f_5fdc_8fef, "clouds");

        terrain::draw_mountains(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0x35f1_c278_0b78_a982, "mountains");

        entities::draw_birds(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0x2385_999e_d9ee_8d74, "birds");
    }

    #[test]
    fn backdrop_scenes_match_c99_oracle_bit_exact() {
        struct GoldenScene {
            name: &'static str,
            vw: i32,
            vh: i32,
            t: f32,
            jt: f32,
            steer: f32,
            thr: f32,
            expected_hash: u64,
        }

        let scenes = [
            GoldenScene {
                name: "intro_start",
                vw: 1920,
                vh: 1080,
                t: 0.05,
                jt: 0.05,
                steer: 0.0,
                thr: 0.0,
                expected_hash: 0x8b02_0b02_e170_4f97,
            },
            GoldenScene {
                name: "valley",
                vw: 1920,
                vh: 1080,
                t: 8.00,
                jt: 8.00,
                steer: 0.0,
                thr: 0.0,
                expected_hash: 0x9e62_8c0d_7b07_3ffa,
            },
            GoldenScene {
                name: "coast",
                vw: 1920,
                vh: 1080,
                t: 20.00,
                jt: 20.00,
                steer: 0.0,
                thr: 0.0,
                expected_hash: 0xb4f8_5411_dfc2_133c,
            },
            GoldenScene {
                name: "alpine",
                vw: 1920,
                vh: 1080,
                t: 35.00,
                jt: 35.00,
                steer: 0.0,
                thr: 0.0,
                expected_hash: 0x2385_999e_d9ee_8d74,
            },
            GoldenScene {
                name: "portrait_coast",
                vw: 390,
                vh: 844,
                t: 20.00,
                jt: 20.00,
                steer: 0.30,
                thr: 0.40,
                expected_hash: 0xff63_1412_2dfb_e71a,
            },
            GoldenScene {
                name: "shooting_star",
                vw: 1920,
                vh: 1080,
                t: 7.75,
                jt: 7.75,
                steer: 0.0,
                thr: 0.0,
                expected_hash: 0x64e8_cd86_24dd_b60d,
            },
            GoldenScene {
                name: "steer_boost",
                vw: 1920,
                vh: 1080,
                t: 10.00,
                jt: 10.00,
                steer: 0.85,
                thr: 0.95,
                expected_hash: 0x4946_9570_6b60_7dc6,
            },
        ];

        for s in scenes {
            let mut fb = Framebuffer::new();
            fb.resize(s.vw, s.vh);
            let c = FrameCtx::new(fb.width(), fb.height(), s.t, s.jt, s.steer, s.thr);
            render_backdrop(&c, &mut fb);
            assert_eq!(
                fnv1a_fb(fb.as_slice()),
                s.expected_hash,
                "backdrop hash mismatch on scene `{}`",
                s.name
            );
        }
    }
}
