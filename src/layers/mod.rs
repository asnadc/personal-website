//! Composable pure rendering layers (`(&FrameCtx, &mut Framebuffer)`).

pub mod entities;
pub mod sky;
pub mod terrain;
pub mod urban;

use crate::fb::Framebuffer;
use crate::scene::FrameCtx;

/// Render all 11 procedural layers in Painter's Algorithm order (back to front).
pub fn render_journey(c: &FrameCtx, fb: &mut Framebuffer) {
    sky::draw_sky(c, fb);
    sky::draw_stars(c, fb);
    sky::draw_aurora(c, fb);
    sky::draw_sunset_sun(c, fb);
    sky::draw_clouds(c, fb);
    terrain::draw_mountains(c, fb);
    entities::draw_birds(c, fb);
    terrain::draw_ground(c, fb);
    urban::draw_urban_blocks(c, fb);
    entities::draw_snow(c, fb);
    entities::draw_vehicle(c, fb);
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
    fn coast_all_11_layers_match_c99_oracle_step_by_step() {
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

        terrain::draw_ground(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0x3b66_3c7f_a686_e267, "ground");

        urban::draw_urban_blocks(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0xe8b5_2c3c_69b4_82e6, "urban");

        entities::draw_snow(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0xe8b5_2c3c_69b4_82e6, "snow");

        entities::draw_vehicle(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0x3f5c_3ab7_7275_d786, "vehicle");
    }

    #[test]
    fn alpine_all_11_layers_match_c99_oracle_step_by_step() {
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

        terrain::draw_ground(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0xbe0a_afd4_4d17_9675, "ground");

        urban::draw_urban_blocks(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0x3d3f_254e_1b75_8602, "urban");

        entities::draw_snow(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0x3a16_f05f_3c3d_ed6a, "snow");

        entities::draw_vehicle(&c, &mut fb);
        assert_eq!(fnv1a_fb(fb.as_slice()), 0xb54a_d021_825a_41d6, "vehicle");
    }

    #[test]
    fn full_12_golden_frames_match_c99_oracle_bit_exact() {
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
                expected_hash: 0xacd2_8f81_4dff_2194,
            },
            GoldenScene {
                name: "intro_morph",
                vw: 1920,
                vh: 1080,
                t: 1.50,
                jt: 1.50,
                steer: 0.0,
                thr: 0.0,
                expected_hash: 0x8c09_d38d_fa1c_65c7,
            },
            GoldenScene {
                name: "valley",
                vw: 1920,
                vh: 1080,
                t: 8.00,
                jt: 8.00,
                steer: 0.0,
                thr: 0.0,
                expected_hash: 0x0b71_9164_327b_1c76,
            },
            GoldenScene {
                name: "val_to_coast",
                vw: 1920,
                vh: 1080,
                t: 13.00,
                jt: 13.00,
                steer: 0.2,
                thr: 0.0,
                expected_hash: 0x6425_173f_3a65_5ff6,
            },
            GoldenScene {
                name: "coast",
                vw: 1920,
                vh: 1080,
                t: 20.00,
                jt: 20.00,
                steer: 0.0,
                thr: 0.0,
                expected_hash: 0x3f5c_3ab7_7275_d786,
            },
            GoldenScene {
                name: "coast_to_alp",
                vw: 1920,
                vh: 1080,
                t: 28.00,
                jt: 28.00,
                steer: -0.3,
                thr: 0.0,
                expected_hash: 0xf224_3fca_1157_bd6d,
            },
            GoldenScene {
                name: "alpine",
                vw: 1920,
                vh: 1080,
                t: 35.00,
                jt: 35.00,
                steer: 0.0,
                thr: 0.0,
                expected_hash: 0xb54a_d021_825a_41d6,
            },
            GoldenScene {
                name: "alp_to_val",
                vw: 1920,
                vh: 1080,
                t: 43.00,
                jt: 43.00,
                steer: 0.0,
                thr: 0.0,
                expected_hash: 0x7abe_f1ab_ecf0_0de6,
            },
            GoldenScene {
                name: "steer_boost",
                vw: 1920,
                vh: 1080,
                t: 10.00,
                jt: 10.00,
                steer: 0.85,
                thr: 0.95,
                expected_hash: 0x4dc3_f51f_af98_279e,
            },
            GoldenScene {
                name: "steer_brake",
                vw: 1920,
                vh: 1080,
                t: 22.00,
                jt: 22.00,
                steer: -0.75,
                thr: -0.85,
                expected_hash: 0x179e_e627_b9b4_777a,
            },
            GoldenScene {
                name: "portrait_coast",
                vw: 390,
                vh: 844,
                t: 20.00,
                jt: 20.00,
                steer: 0.30,
                thr: 0.40,
                expected_hash: 0xfac2_55c9_3171_0c53,
            },
            GoldenScene {
                name: "shooting_star",
                vw: 1920,
                vh: 1080,
                t: 7.75,
                jt: 7.75,
                steer: 0.0,
                thr: 0.0,
                expected_hash: 0xd0fe_7b5c_cd9f_a652,
            },
        ];

        for s in scenes {
            let mut fb = Framebuffer::new();
            fb.resize(s.vw, s.vh);
            let c = FrameCtx::new(fb.width(), fb.height(), s.t, s.jt, s.steer, s.thr);
            render_journey(&c, &mut fb);
            assert_eq!(
                fnv1a_fb(fb.as_slice()),
                s.expected_hash,
                "full golden frame hash mismatch on scene `{}`",
                s.name
            );
        }
    }
}
