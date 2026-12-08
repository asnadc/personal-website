//! Layer 9: procedural multi-tier futuristic urbanism with 5 kitbashed
//! architectural archetypes, building-local facade detailing, contact AO,
//! rooftop tech crowns, and inter-tier elevated skybridges.

use crate::fb::Framebuffer;
use crate::math::{clamp_f, clamp_i, depth_fog, floor_i, hash_f, hash_u32, lerp_f};
use crate::scene::{
    BLOCK_SPACING, BLOCK_X_SCALE, BiomeWeights, DEPTH_BASE, FrameCtx, NUM_BLOCK_ROWS, TRAVEL_SPEED,
};

#[derive(Copy, Clone, PartialEq, Eq)]
enum BiomeKind {
    Valley,
    Coast,
    Alpine,
}

#[derive(Copy, Clone, PartialEq, Eq)]
enum DistrictZone {
    Downtown,
    CivicCampus,
    Industrial,
}

impl DistrictZone {
    #[inline]
    const fn from_rem3(v: u32) -> Self {
        match v {
            0 => Self::Downtown,
            1 => Self::CivicCampus,
            _ => Self::Industrial,
        }
    }
}

#[derive(Copy, Clone, PartialEq, Eq)]
enum Archetype {
    SteppedSkyscraper,
    TaperedArcology,
    CantileverTower,
    DomePavilion,
    TwinShaftComplex,
}

impl Archetype {
    #[inline]
    const fn from_rem5(v: u32) -> Self {
        match v {
            0 => Self::SteppedSkyscraper,
            1 => Self::TaperedArcology,
            2 => Self::CantileverTower,
            3 => Self::DomePavilion,
            _ => Self::TwinShaftComplex,
        }
    }
}

#[derive(Copy, Clone, PartialEq, Eq)]
enum FacadeStyle {
    Ribbon,
    VerticalFins,
    AsymmetricCells,
    UpperGallery,
}

impl FacadeStyle {
    #[inline]
    const fn from_bits(v: u32) -> Self {
        match v & 3 {
            0 => Self::Ribbon,
            1 => Self::VerticalFins,
            2 => Self::AsymmetricCells,
            _ => Self::UpperGallery,
        }
    }
}

/// Compact 16-byte architectural material palette in `.rodata`.
struct ArchPalette {
    fr: u8,
    fg: u8,
    fb_c: u8,
    sr: u8,
    sg: u8,
    sb_c: u8,
    rr: u8,
    rg: u8,
    rb: u8,
    wr: u8,
    wg: u8,
    wb: u8,
    ar: u8,
    ag: u8,
    ab: u8,
    snow_cap: bool,
}

const PAL_VALLEY: ArchPalette = ArchPalette {
    fr: 11,
    fg: 22,
    fb_c: 44,
    sr: 19,
    sg: 38,
    sb_c: 68,
    rr: 58,
    rg: 152,
    rb: 198,
    wr: 72,
    wg: 218,
    wb: 248,
    ar: 235,
    ag: 182,
    ab: 112,
    snow_cap: false,
};

const PAL_COAST: ArchPalette = ArchPalette {
    fr: 24,
    fg: 16,
    fb_c: 38,
    sr: 42,
    sg: 24,
    sb_c: 50,
    rr: 155,
    rg: 76,
    rb: 94,
    wr: 248,
    wg: 162,
    wb: 96,
    ar: 245,
    ag: 108,
    ab: 148,
    snow_cap: false,
};

const PAL_ALPINE: ArchPalette = ArchPalette {
    fr: 16,
    fg: 32,
    fb_c: 54,
    sr: 28,
    sg: 52,
    sb_c: 78,
    rr: 96,
    rg: 174,
    rb: 208,
    wr: 108,
    wg: 238,
    wb: 222,
    ar: 175,
    ag: 228,
    ab: 255,
    snow_cap: true,
};

struct TierSlot {
    sx: i32,
    hw: i32,
    bh: i32,
    archetype: Archetype,
    fog: f32,
    seed: u32,
}

fn draw_contact_ao(fb: &mut Framebuffer, cx: i32, base_y: i32, half_w: i32, fog: f32) {
    if half_w < 1 || base_y < 0 || base_y >= fb.height() {
        return;
    }
    let x0 = cx - half_w - 1;
    let x1 = cx + half_w + 1;
    if x1 < 0 || x0 >= fb.width() {
        return;
    }
    let x0 = x0.max(0);
    let x1 = x1.min(fb.width() - 1);

    let a0 = 0.34 * fog;
    let a1 = 0.18 * fog;
    let has_next = base_y + 1 < fb.height();
    for x in x0..=x1 {
        fb.blend_alpha(x, base_y, 0, 4, 12, a0);
        if has_next {
            fb.blend_alpha(x, base_y + 1, 0, 4, 12, a1);
        }
    }
}

/// Taperable 2-face 3D prism with 4 building-local facade styles (zero shimmer).
/// Scalar parameters avoid linear-memory stack spills across the 10 call sites on `wasm32`.
#[allow(clippy::too_many_arguments)]
fn draw_prism(
    c: &FrameCtx,
    fb: &mut Framebuffer,
    p: &ArchPalette,
    cx: i32,
    base_y: i32,
    bot_hw: i32,
    top_hw: i32,
    height: i32,
    side: i32,
    fog: f32,
    seed: u32,
    facade: FacadeStyle,
    num_floors: i32,
    roof_slant: i32,
) {
    if height < 2 {
        return;
    }
    let bot_hw = bot_hw.max(1);
    let top_hw = top_hw.max(1);

    let max_hw = bot_hw.max(top_hw);
    let y0 = base_y - height;
    if cx + max_hw < 0 || cx - max_hw >= fb.width() || base_y < 0 || y0 >= fb.height() {
        return;
    }

    let fog_r = c.fog_r as f32;
    let fog_g = c.fog_g as f32;
    let fog_b = c.fog_b as f32;

    let f_r = lerp_f(fog_r, f32::from(p.fr), fog) as i32;
    let f_g = lerp_f(fog_g, f32::from(p.fg), fog) as i32;
    let f_b = lerp_f(fog_b, f32::from(p.fb_c), fog) as i32;

    let s_r = lerp_f(fog_r, f32::from(p.sr), fog) as i32;
    let s_g = lerp_f(fog_g, f32::from(p.sg), fog) as i32;
    let s_b = lerp_f(fog_b, f32::from(p.sb_c), fog) as i32;

    let r_r = lerp_f(fog_r, f32::from(p.rr), fog) as i32;
    let r_g = lerp_f(fog_g, f32::from(p.rg), fog) as i32;
    let r_b = lerp_f(fog_b, f32::from(p.rb), fog) as i32;

    let use_alt = ((seed >> 9) & 3) == 0;
    let w_r = lerp_f(fog_r, f32::from(if use_alt { p.ar } else { p.wr }), fog) as i32;
    let w_g = lerp_f(fog_g, f32::from(if use_alt { p.ag } else { p.wg }), fog) as i32;
    let w_b = lerp_f(fog_b, f32::from(if use_alt { p.ab } else { p.wb }), fog) as i32;

    let sn_r = lerp_f(fog_r, 188.0, fog) as i32;
    let sn_g = lerp_f(fog_g, 224.0, fog) as i32;
    let sn_b = lerp_f(fog_b, 244.0, fog) as i32;

    let slant_h = if roof_slant != 0 && height >= 8 && top_hw >= 3 {
        (height / 5).min(6)
    } else {
        0
    };

    // Calm vertical accent band on the road-facing side of select tall buildings.
    let has_side_band = height >= 18 && max_hw >= 5 && ((seed >> 13) & 3) == 0;
    let sb_y0 = slant_h + height / 6;
    let sb_y1 = (height * 5) / 6;

    let y_start = y0.max(0);
    let y_end = base_y.min(fb.height() - 1);

    for y in y_start..=y_end {
        let dy = y - y0;
        let hw = (top_hw + ((bot_hw - top_hw) * dy) / height).max(1);

        let mut x0 = cx - hw;
        let mut x1 = cx + hw;

        if slant_h > 0 && dy < slant_h {
            let trim = ((slant_h - dy) * hw) / (slant_h + 1);
            if roof_slant > 0 {
                x0 += trim;
            } else {
                x1 -= trim;
            }
            if x0 > x1 {
                continue;
            }
        }

        if dy == 0 {
            if p.snow_cap {
                fb.draw_hline(x0, x1, y, sn_r, sn_g, sn_b);
            } else {
                fb.draw_hline(x0, x1, y, r_r, r_g, r_b);
            }
            continue;
        }

        let cur_w = x1 - x0;
        let mut side_w = (cur_w * 2) / 9;
        if side_w < 1 && cur_w >= 4 {
            side_w = 1;
        }
        let split_x = if side < 0 { x1 - side_w } else { x0 + side_w };

        if side < 0 {
            fb.draw_hline(x0, split_x, y, f_r, f_g, f_b);
            if split_x < x1 {
                fb.draw_hline(split_x + 1, x1, y, s_r, s_g, s_b);
            }
        } else {
            if x0 < split_x {
                fb.draw_hline(x0, split_x - 1, y, s_r, s_g, s_b);
            }
            fb.draw_hline(split_x, x1, y, f_r, f_g, f_b);
        }

        // Slanted roofline highlight or snow cap along the angled edge.
        if slant_h > 0 && dy < slant_h {
            let ex = if roof_slant > 0 { x0 } else { x1 };
            if p.snow_cap {
                fb.put_px(ex, y, sn_r, sn_g, sn_b);
            } else {
                fb.put_px(ex, y, r_r, r_g, r_b);
            }
        }

        // Vertical bevel highlight on the road-facing corner.
        if cur_w >= 5 {
            fb.put_px(split_x, y, r_r, r_g, r_b);
        }

        // Vertical luminous trim inset on the road-facing side face.
        if has_side_band && side_w >= 2 && dy >= sb_y0 && dy <= sb_y1 {
            let bx = if side < 0 {
                split_x + 1 + side_w / 2
            } else {
                split_x - 1 - side_w / 2
            };
            fb.put_px(bx, y, w_r, w_g, w_b);
        }

        // Style 1: Vertical luminous fins running cleanly along the facade.
        if facade == FacadeStyle::VerticalFins
            && cur_w >= 5
            && dy >= slant_h + 2
            && dy <= height - 2
        {
            let fx0 = if side < 0 { x0 + 1 } else { split_x + 1 };
            let fx1 = if side < 0 { split_x - 1 } else { x1 - 1 };
            let fw = fx1 - fx0;
            if fw >= 2 {
                fb.put_px(fx0 + fw / 2, y, w_r, w_g, w_b);
                if fw >= 8 {
                    fb.put_px(fx0 + fw / 4, y, w_r, w_g, w_b);
                    fb.put_px(fx0 + (fw * 3) / 4, y, w_r, w_g, w_b);
                }
            }
        }
    }

    // Styles 0, 2, 3: Building-local horizontal floor details (locked to facade).
    if facade != FacadeStyle::VerticalFins && num_floors > 1 && height >= 8 && max_hw >= 2 {
        let end_f = if facade == FacadeStyle::UpperGallery {
            2
        } else {
            num_floors
        };

        for f in 1..end_f {
            let fh = hash_u32(seed ^ (f * 31) as u32);
            if facade != FacadeStyle::UpperGallery && (fh & 3) == 0 {
                continue;
            }

            let wy = y0 + (f * height) / num_floors;
            if wy <= y0 + slant_h + 1 || wy >= base_y - 1 {
                continue;
            }

            let dy = wy - y0;
            let hw = top_hw + ((bot_hw - top_hw) * dy) / height;
            if hw < 2 {
                continue;
            }

            let x0 = cx - hw;
            let x1 = cx + hw;
            let mut side_w = ((x1 - x0) * 2) / 9;
            if side_w < 1 && (x1 - x0) >= 4 {
                side_w = 1;
            }
            let split_x = if side < 0 { x1 - side_w } else { x0 + side_w };

            let fx0 = if side < 0 { x0 + 2 } else { split_x + 2 };
            let fx1 = if side < 0 { split_x - 2 } else { x1 - 2 };
            let fw = fx1 - fx0 + 1;
            if fw < 2 {
                continue;
            }

            if facade == FacadeStyle::Ribbon || facade == FacadeStyle::UpperGallery {
                // Continuous architectural ribbon window or brutalist upper gallery.
                fb.draw_hline(fx0, fx1, wy, w_r, w_g, w_b);
                if fw >= 7 && facade == FacadeStyle::Ribbon {
                    fb.put_px(fx0 + fw / 2, wy, f_r, f_g, f_b);
                }
            } else {
                // Style 2: Asymmetric lit window cells in local facade coordinates.
                let cols = if fw >= 10 {
                    4
                } else if fw >= 5 {
                    3
                } else {
                    2
                };
                for col in 0..cols {
                    if ((fh >> (col + 2)) & 3) == 0 {
                        continue;
                    }
                    let wx0 = fx0 + (col * fw) / cols;
                    let wx1 = (fx0 + ((col + 1) * fw) / cols - 2).max(wx0);
                    fb.draw_hline(wx0, wx1, wy, w_r, w_g, w_b);
                }
            }
        }
    }
}

/// Geodesic / observatory dome with directional shading and latitude accents.
/// Scalar parameters avoid linear-memory stack spills on `wasm32`.
#[allow(clippy::too_many_arguments)]
fn draw_dome(
    c: &FrameCtx,
    fb: &mut Framebuffer,
    p: &ArchPalette,
    cx: i32,
    base_y: i32,
    rx: i32,
    ry: i32,
    side: i32,
    fog: f32,
) {
    if rx < 2 || ry < 2 {
        return;
    }
    if cx + rx < 0 || cx - rx >= fb.width() || base_y < 0 || base_y - ry >= fb.height() {
        return;
    }

    let inv_rx2 = 1.0 / (rx * rx) as f32;
    let inv_ry2 = 1.0 / (ry * ry) as f32;

    let dy_min = if base_y >= fb.height() {
        base_y - (fb.height() - 1)
    } else {
        0
    };
    let dy_max = ry.min(base_y);

    let dx_min = (-rx).max(-cx);
    let dx_max = rx.min(fb.width() - 1 - cx);

    let fog_r = c.fog_r as f32;
    let fog_g = c.fog_g as f32;
    let fog_b = c.fog_b as f32;
    let p_fr = f32::from(p.fr);
    let p_fg = f32::from(p.fg);
    let p_fb = f32::from(p.fb_c);
    let p_rr = f32::from(p.rr);
    let p_rg = f32::from(p.rg);
    let p_rb = f32::from(p.rb);
    let p_wr = f32::from(p.wr);
    let p_wg = f32::from(p.wg);
    let p_wb = f32::from(p.wb);

    for dy in dy_min..=dy_max {
        let y = base_y - dy;
        let ny = dy as f32 / ry as f32;
        let dy2 = (dy * dy) as f32 * inv_ry2;

        for dx in dx_min..=dx_max {
            let d2 = (dx * dx) as f32 * inv_rx2 + dy2;
            if d2 > 1.0 {
                continue;
            }

            let nx = dx as f32 / rx as f32;
            let lit = if side < 0 {
                nx * 0.45 + 0.50
            } else {
                -nx * 0.45 + 0.50
            };
            let lit = clamp_f(lit + ny * 0.35, 0.0, 1.0);

            let mut br = lerp_f(p_fr, p_rr, lit * 0.72);
            let mut bg = lerp_f(p_fg, p_rg, lit * 0.72);
            let mut bb = lerp_f(p_fb, p_rb, lit * 0.72);

            // Subtle luminous latitude ring near dome base.
            if dy == 1 || (ry >= 7 && dy == ry / 2 && (dx & 1) == 0) {
                br = lerp_f(br, p_wr, 0.55);
                bg = lerp_f(bg, p_wg, 0.55);
                bb = lerp_f(bb, p_wb, 0.55);
            } else if p.snow_cap && ny > 0.72 {
                br = lerp_f(br, 188.0, 0.65);
                bg = lerp_f(bg, 224.0, 0.65);
                bb = lerp_f(bb, 244.0, 0.65);
            }

            fb.put_px(
                cx + dx,
                y,
                lerp_f(fog_r, br, fog) as i32,
                lerp_f(fog_g, bg, fog) as i32,
                lerp_f(fog_b, bb, fog) as i32,
            );
        }
    }
}

/// Enclosed elevated skybridge connecting two same-row buildings.
/// Scalar parameters avoid linear-memory stack spills on `wasm32`.
#[allow(clippy::too_many_arguments)]
fn draw_skybridge(
    c: &FrameCtx,
    fb: &mut Framebuffer,
    p: &ArchPalette,
    mut x_a: i32,
    mut x_b: i32,
    y_mid: i32,
    height: i32,
    fog: f32,
) {
    if x_a > x_b {
        core::mem::swap(&mut x_a, &mut x_b);
    }
    let span = x_b - x_a;
    if span < 4 || height < 2 {
        return;
    }
    if x_b < 0 || x_a >= fb.width() {
        return;
    }

    let y_top = y_mid - height / 2;
    let y_bot = y_top + height - 1;
    if y_bot < 0 || y_top >= fb.height() {
        return;
    }

    let fog_r = c.fog_r as f32;
    let fog_g = c.fog_g as f32;
    let fog_b = c.fog_b as f32;

    let top_r = lerp_f(fog_r, if p.snow_cap { 185.0 } else { f32::from(p.rr) }, fog) as i32;
    let top_g = lerp_f(fog_g, if p.snow_cap { 222.0 } else { f32::from(p.rg) }, fog) as i32;
    let top_b = lerp_f(fog_b, if p.snow_cap { 242.0 } else { f32::from(p.rb) }, fog) as i32;

    let hull_r = lerp_f(fog_r, f32::from(p.fr) * 0.85, fog) as i32;
    let hull_g = lerp_f(fog_g, f32::from(p.fg) * 0.85, fog) as i32;
    let hull_b = lerp_f(fog_b, f32::from(p.fb_c) * 0.85, fog) as i32;

    let gls_r = lerp_f(fog_r, lerp_f(f32::from(p.sr), f32::from(p.wr), 0.78), fog) as i32;
    let gls_g = lerp_f(fog_g, lerp_f(f32::from(p.sg), f32::from(p.wg), 0.78), fog) as i32;
    let gls_b = lerp_f(fog_b, lerp_f(f32::from(p.sb_c), f32::from(p.wb), 0.78), fog) as i32;

    fb.draw_hline(x_a, x_b, y_top, top_r, top_g, top_b);
    if y_bot > y_top {
        fb.draw_hline(x_a, x_b, y_bot, hull_r, hull_g, hull_b);
    }

    // Enclosed glass transit corridor with bridge-local structural ribs.
    let rib_count = if span >= 20 {
        5
    } else if span >= 10 {
        3
    } else {
        2
    };
    for y in (y_top + 1)..y_bot {
        fb.draw_hline(x_a, x_b, y, gls_r, gls_g, gls_b);
        for r in 1..rib_count {
            let rx = x_a + (r * span) / rib_count;
            fb.put_px(rx, y, hull_r, hull_g, hull_b);
        }
    }

    // Subtle drop shadow underneath the bridge deck.
    if y_bot + 1 < fb.height() {
        let sx0 = x_a.max(0);
        let sx1 = x_b.min(fb.width() - 1);
        let sa = 0.22 * fog;
        for x in sx0..=sx1 {
            fb.blend_alpha(x, y_bot + 1, 0, 4, 12, sa);
        }
    }
}

/// Rooftop tech crowns: spires, twin masts, or elevated helipad deck.
/// Scalar parameters avoid linear-memory stack spills on `wasm32`.
#[allow(clippy::too_many_arguments)]
fn draw_crown(
    c: &FrameCtx,
    fb: &mut Framebuffer,
    p: &ArchPalette,
    cx: i32,
    top_y: i32,
    hw: i32,
    spire_h: i32,
    fog: f32,
    seed: u32,
) {
    if spire_h < 2 {
        return;
    }
    let mr = lerp_f(c.fog_r as f32, f32::from(p.rr) * 0.85, fog) as i32;
    let mg = lerp_f(c.fog_g as f32, f32::from(p.rg) * 0.85, fog) as i32;
    let mb = lerp_f(c.fog_b as f32, f32::from(p.rb) * 0.85, fog) as i32;

    let kind = (seed >> 11) & 3;
    if kind == 0 && hw >= 3 {
        // Twin asymmetric relay masts.
        let span = hw / 2;
        for k in 0..2 {
            let sx = cx + if k == 0 { -span } else { span };
            let sh = if k == 1 {
                ((spire_h * 3) / 4).max(2)
            } else {
                spire_h.max(2)
            };
            for my in 1..=sh {
                fb.put_px(sx, top_y - my, mr, mg, mb);
            }
            fb.blend_add(
                sx,
                top_y - sh - 1,
                (f32::from(p.ar) * 0.55 * fog) as i32,
                (f32::from(p.ag) * 0.55 * fog) as i32,
                (f32::from(p.ab) * 0.55 * fog) as i32,
            );
        }
    } else if kind == 1 && hw >= 3 {
        // Elevated helipad / beacon deck with twin corner lights.
        let dw = if hw > 6 { 5 } else { hw - 1 };
        fb.draw_hline(cx - dw, cx + dw, top_y - 1, mr, mg, mb);
        let lr = (f32::from(p.wr) * 0.50 * fog) as i32;
        let lg = (f32::from(p.wg) * 0.50 * fog) as i32;
        let lb = (f32::from(p.wb) * 0.50 * fog) as i32;
        fb.blend_add(cx - dw, top_y - 2, lr, lg, lb);
        fb.blend_add(cx + dw, top_y - 2, lr, lg, lb);
    } else {
        // Single slender comms spire with cross-bar and steady summit beacon.
        for my in 1..=spire_h {
            fb.put_px(cx, top_y - my, mr, mg, mb);
        }
        if spire_h >= 5 {
            let cy = top_y - (spire_h * 2) / 3;
            fb.draw_hline(cx - 1, cx + 1, cy, mr, mg, mb);
        }
        fb.blend_add(
            cx,
            top_y - spire_h - 1,
            (f32::from(p.ar) * 0.55 * fog) as i32,
            (f32::from(p.ag) * 0.55 * fog) as i32,
            (f32::from(p.ab) * 0.55 * fog) as i32,
        );
    }
}

/// Assemble a multi-part building from precomputed slot geometry.
#[allow(clippy::too_many_arguments)]
fn draw_kitbash_building(
    c: &FrameCtx,
    fb: &mut Framebuffer,
    pal: &ArchPalette,
    sy: i32,
    biome: BiomeKind,
    sl: &TierSlot,
    side: i32,
    tier: i32,
) {
    let sx = sl.sx;
    let hw = sl.hw;
    let bh = sl.bh;
    let fog = sl.fog;
    let seed = sl.seed;
    let h0 = hash_u32(seed);
    let facade = FacadeStyle::from_bits(h0 >> 2);

    draw_contact_ao(fb, sx, sy, hw, fog);

    match sl.archetype {
        Archetype::SteppedSkyscraper => {
            let slant = if ((h0 >> 8) & 3) == 0 { side } else { 0 };
            let floors = match tier {
                0 => 4,
                1 => 7,
                _ => 10,
            };
            draw_prism(
                c, fb, pal, sx, sy, hw, hw, bh, side, fog, seed, facade, floors, slant,
            );
            if bh >= 10 && hw >= 3 {
                let ch = bh / 4;
                let cw = (hw * 3) / 5;
                draw_prism(
                    c,
                    fb,
                    pal,
                    sx,
                    sy - bh,
                    cw,
                    cw,
                    ch,
                    side,
                    fog,
                    seed + 5,
                    FacadeStyle::UpperGallery,
                    3,
                    0,
                );
                if tier >= 1 && ((h0 >> 10) & 1) != 0 {
                    draw_crown(c, fb, pal, sx, sy - bh - ch, cw, ch / 2 + 2, fog, seed);
                }
            }
        }
        Archetype::TaperedArcology => {
            let taper = if biome == BiomeKind::Alpine { 45 } else { 60 };
            let top_hw = ((hw * taper) / 100).max(1);
            let floors = match tier {
                0 => 4,
                1 => 7,
                _ => 9,
            };
            draw_prism(
                c, fb, pal, sx, sy, hw, top_hw, bh, side, fog, seed, facade, floors, 0,
            );
            if bh >= 12 && top_hw >= 2 {
                let ch = bh / 6;
                draw_prism(
                    c,
                    fb,
                    pal,
                    sx,
                    sy - bh,
                    top_hw,
                    top_hw,
                    ch,
                    side,
                    fog,
                    seed + 6,
                    FacadeStyle::UpperGallery,
                    2,
                    0,
                );
                draw_crown(c, fb, pal, sx, sy - bh - ch, top_hw, ch + 2, fog, seed + 3);
            }
        }
        Archetype::CantileverTower => {
            let shaft_h = (bh * 3) / 5;
            let shaft_w = ((hw * 2) / 3).max(1);
            draw_prism(
                c,
                fb,
                pal,
                sx,
                sy,
                shaft_w,
                shaft_w,
                shaft_h,
                side,
                fog,
                seed,
                FacadeStyle::VerticalFins,
                5,
                0,
            );
            let head_h = bh - shaft_h;
            let head_top = ((hw * 9) / 10).max(shaft_w);
            draw_prism(
                c,
                fb,
                pal,
                sx,
                sy - shaft_h,
                shaft_w,
                head_top,
                head_h,
                side,
                fog,
                seed + 7,
                FacadeStyle::Ribbon,
                4,
                side,
            );
            if tier >= 1 && head_h >= 6 {
                draw_crown(
                    c,
                    fb,
                    pal,
                    sx,
                    sy - bh,
                    head_top,
                    bh / 7 + 1,
                    fog,
                    seed + 19,
                );
            }
        }
        Archetype::DomePavilion => {
            let pod_h = ((bh * 3) / 5).max(3);
            draw_prism(
                c,
                fb,
                pal,
                sx,
                sy,
                hw,
                (hw * 9) / 10,
                pod_h,
                side,
                fog,
                seed,
                FacadeStyle::Ribbon,
                4,
                0,
            );
            let rx = (hw * 7) / 10;
            let ry = (bh - pod_h).min(rx + 2);
            if rx >= 2 && ry >= 2 {
                draw_dome(c, fb, pal, sx, sy - pod_h, rx, ry, side, fog);
            }
        }
        Archetype::TwinShaftComplex => {
            let pod_h = (bh / 3).max(3);
            draw_prism(
                c,
                fb,
                pal,
                sx,
                sy,
                hw,
                hw,
                pod_h,
                side,
                fog,
                seed,
                FacadeStyle::Ribbon,
                3,
                0,
            );
            if hw >= 3 {
                let tw = ((hw * 3) / 8).max(1);
                let off = hw - tw;
                let h_a = bh - pod_h;
                let h_b = (h_a * 4) / 5;
                draw_prism(
                    c,
                    fb,
                    pal,
                    sx - off,
                    sy - pod_h,
                    tw,
                    tw,
                    h_a,
                    side,
                    fog,
                    seed + 11,
                    facade,
                    6,
                    0,
                );
                draw_prism(
                    c,
                    fb,
                    pal,
                    sx + off,
                    sy - pod_h,
                    tw,
                    tw,
                    h_b,
                    side,
                    fog,
                    seed + 13,
                    facade,
                    5,
                    0,
                );
                if h_b >= 8 && off >= 3 {
                    let br_h = clamp_i(h_b / 8, 2, 4);
                    let br_y = sy - pod_h - (h_b * 3) / 5;
                    draw_skybridge(c, fb, pal, sx - off + tw, sx + off - tw, br_y, br_h, fog);
                }
                if tier >= 1 && h_a >= 10 {
                    draw_crown(
                        c,
                        fb,
                        pal,
                        sx - off,
                        sy - pod_h - h_a,
                        tw,
                        h_a / 5,
                        fog,
                        seed + 23,
                    );
                }
            }
        }
    }
}

#[allow(clippy::too_many_arguments)]
fn build_tier_slot(
    row_id: i32,
    road_cx: f32,
    px_per_u: f32,
    fog: f32,
    biome: BiomeKind,
    side: i32,
    zone: DistrictZone,
    tier: i32,
) -> Option<TierSlot> {
    let seed = (row_id * 29 + tier * 7 + if side < 0 { 3 } else { 17 }) as u32;
    let h0 = hash_u32(seed);
    let occ = h0 & 7;

    match tier {
        0 | 2 => {
            if zone == DistrictZone::CivicCampus && occ < 3 {
                return None;
            }
            if zone != DistrictZone::CivicCampus && occ < 2 {
                return None;
            }
        }
        _ => {
            if zone == DistrictZone::Downtown && occ == 0 {
                return None;
            }
            if zone != DistrictZone::Downtown && occ < 2 {
                return None;
            }
        }
    }

    let mut archetype = Archetype::from_rem5((h0 >> 4) % 5);
    if zone == DistrictZone::CivicCampus && (h0 & 1) != 0 {
        archetype = Archetype::DomePavilion;
    }
    if zone == DistrictZone::Industrial && archetype == Archetype::DomePavilion {
        archetype = Archetype::TaperedArcology;
    }
    if biome == BiomeKind::Coast && tier == 0 {
        archetype = Archetype::DomePavilion;
    }
    if biome == BiomeKind::Alpine && archetype == Archetype::TwinShaftComplex {
        archetype = Archetype::TaperedArcology;
    }

    let (w_u, mut h_u) = match tier {
        0 => (
            0.38 + hash_f(seed + 2) * 0.20,
            if zone == DistrictZone::Downtown {
                0.72
            } else {
                0.52
            } + hash_f(seed + 3) * 0.55,
        ),
        1 => (
            0.48 + hash_f(seed + 2) * 0.30,
            if zone == DistrictZone::CivicCampus {
                1.15
            } else {
                1.55
            } + hash_f(seed + 3) * 1.25,
        ),
        _ => (
            0.78 + hash_f(seed + 2) * 0.52,
            if zone == DistrictZone::CivicCampus {
                2.05
            } else {
                2.65
            } + hash_f(seed + 3) * 1.95,
        ),
    };
    if biome == BiomeKind::Coast {
        h_u *= 0.82;
    }

    let hw = ((w_u * px_per_u) as i32).max(1);
    let bh = (h_u * px_per_u) as i32;
    if bh < 3 {
        return None;
    }

    let (lat_min, lat_rng, fog_scale) = match tier {
        0 => (1.92, 0.28, 1.0),
        1 => (3.18, 0.68, 0.89),
        _ => (5.05, 1.65, 0.74),
    };
    let lateral = lat_min + hash_f(seed + 1) * lat_rng;

    Some(TierSlot {
        sx: (road_cx + side as f32 * lateral * px_per_u) as i32,
        hw,
        bh,
        archetype,
        fog: fog * fog_scale,
        seed,
    })
}

#[allow(clippy::too_many_arguments)]
fn maybe_draw_inter_tier_bridge(
    c: &FrameCtx,
    fb: &mut Framebuffer,
    pal: &ArchPalette,
    sy: i32,
    br_h: i32,
    biome: BiomeKind,
    side: i32,
    zone: DistrictZone,
    outer: Option<&TierSlot>,
    inner: Option<&TierSlot>,
    outer_tier: i32,
) {
    let (Some(outer), Some(inner)) = (outer, inner) else {
        return;
    };
    if br_h < 2 {
        return;
    }
    let bh_hash = hash_u32(outer.seed ^ 0x51a7);
    let want_bridge = if outer_tier == 2 {
        (zone == DistrictZone::Downtown || biome == BiomeKind::Alpine) && (bh_hash & 3) == 0
    } else {
        (zone != DistrictZone::CivicCampus || biome == BiomeKind::Alpine) && (bh_hash & 1) == 0
    };
    if !want_bridge {
        return;
    }
    let min_h = outer.bh.min(inner.bh);
    if min_h >= 10 {
        let y_br = sy - (min_h * 58) / 100;
        let x_a = outer.sx - side * (outer.hw / 4);
        let x_b = inner.sx;
        let br_fog = 0.5 * (outer.fog + inner.fog);
        draw_skybridge(c, fb, pal, x_a, x_b, y_br, br_h, br_fog);
    }
}

/// Layer 9: depth-sorted urban blocks locked to their birth-time biome and district.
pub fn draw_urban_blocks(c: &FrameCtx, fb: &mut Framebuffer) {
    let travel = c.journey_t * TRAVEL_SPEED;
    let base_row = floor_i(travel / BLOCK_SPACING);
    let depth_k = DEPTH_BASE * c.cam_scale;
    let x_k = BLOCK_X_SCALE / c.cam_scale;

    for i in (0..NUM_BLOCK_ROWS).rev() {
        let row_id = base_row + i;

        // Skip initial rows so city blocks emerge smoothly from horizon fog after intro.
        if row_id < 7 {
            continue;
        }

        let z = row_id as f32 * BLOCK_SPACING - travel + 0.55;
        if z < 0.34 {
            continue;
        }

        let dy = depth_k / z;
        let sy = c.horizon + dy as i32;
        if sy <= c.horizon + 1 || sy >= c.h + 44 {
            continue;
        }

        let norm_y = clamp_f(dy / c.ground_h, 0.0, 1.0);
        let road_cx = c.road_center_x(1.0 - norm_y);
        let px_per_u = dy * x_k;
        let fog = depth_fog(z * c.w_scale);
        if fog < 0.025 {
            continue;
        }

        // Lock scene and urban district at row birth time (zero morphing or sinking).
        let row_t = row_id as f32 * (BLOCK_SPACING / TRAVEL_SPEED);
        let rw = BiomeWeights::at(row_t);

        let (biome, pal) = if rw.coast > 0.50 {
            (BiomeKind::Coast, &PAL_COAST)
        } else if rw.alpine > 0.50 {
            (BiomeKind::Alpine, &PAL_ALPINE)
        } else {
            (BiomeKind::Valley, &PAL_VALLEY)
        };

        let district_id = floor_i(row_id as f32 / 6.0);
        let br_h = ((0.16 * px_per_u) as i32).min(5);

        for side in [-1, 1] {
            // Keep ocean side open on Sunset Coast for uninterrupted sun reflection.
            if side > 0 && rw.coast > 0.30 {
                continue;
            }

            let dist_h = hash_u32((district_id * 97 + if side < 0 { 13 } else { 29 }) as u32);
            let zone = DistrictZone::from_rem3(dist_h % 3);

            // Precompute the 3 lateral tiers aligned to the ground street grid.
            let slot0 = build_tier_slot(row_id, road_cx, px_per_u, fog, biome, side, zone, 0);
            let slot1 = build_tier_slot(row_id, road_cx, px_per_u, fog, biome, side, zone, 1);
            let slot2 = build_tier_slot(row_id, road_cx, px_per_u, fog, biome, side, zone, 2);

            // Draw outer-to-inner: tier 2 -> bridge -> tier 1 -> bridge -> tier 0.
            if let Some(sl) = &slot2 {
                draw_kitbash_building(c, fb, pal, sy, biome, sl, side, 2);
            }
            maybe_draw_inter_tier_bridge(
                c,
                fb,
                pal,
                sy,
                br_h,
                biome,
                side,
                zone,
                slot2.as_ref(),
                slot1.as_ref(),
                2,
            );

            if let Some(sl) = &slot1 {
                draw_kitbash_building(c, fb, pal, sy, biome, sl, side, 1);
            }
            maybe_draw_inter_tier_bridge(
                c,
                fb,
                pal,
                sy,
                br_h,
                biome,
                side,
                zone,
                slot1.as_ref(),
                slot0.as_ref(),
                1,
            );

            if let Some(sl) = &slot0 {
                draw_kitbash_building(c, fb, pal, sy, biome, sl, side, 0);
            }
        }
    }
}
