#pragma once

// Layer 9: procedural multi-tier futuristic urbanism with 5 kitbashed
// architectural archetypes, building-local facade detailing, contact AO,
// rooftop tech crowns, and inter-tier elevated skybridges.
// Uses compact descriptor structs + designated initializers (zero 14-arg functions)
// and strong enum classes inspectable via C++26 Static Reflection (P2996).

#include "../color.hpp"
#include "../config.hpp"
#include "../fb.hpp"
#include "../math.hpp"
#include "../scene.hpp"

namespace pw::layers {

enum class BiomeKind : std::uint8_t {
    Valley,
    Coast,
    Alpine,
};

enum class DistrictZone : std::uint8_t {
    Downtown,
    CivicCampus,
    Industrial,
};

enum class Archetype : std::uint8_t {
    SteppedSkyscraper,
    TaperedArcology,
    CantileverTower,
    DomePavilion,
    TwinShaftComplex,
};

enum class FacadeStyle : std::uint8_t {
    Ribbon,
    VerticalFins,
    AsymmetricCells,
    UpperGallery,
};

// Compact 16-byte architectural material palette in .rodata.
struct ArchPalette {
    Rgb8 front{};
    Rgb8 side{};
    Rgb8 roof{};
    Rgb8 win{};
    Rgb8 alt{};
    bool snow_cap{};
};
static_assert(sizeof(ArchPalette) == 16, "ArchPalette must stay 16 bytes in .rodata");

namespace detail {

[[nodiscard]] constexpr DistrictZone zone_from_rem3(std::uint32_t v) noexcept {
    switch (v) {
    case 0u: return DistrictZone::Downtown;
    case 1u: return DistrictZone::CivicCampus;
    default: return DistrictZone::Industrial;
    }
}

[[nodiscard]] constexpr Archetype archetype_from_rem5(std::uint32_t v) noexcept {
    switch (v) {
    case 0u: return Archetype::SteppedSkyscraper;
    case 1u: return Archetype::TaperedArcology;
    case 2u: return Archetype::CantileverTower;
    case 3u: return Archetype::DomePavilion;
    default: return Archetype::TwinShaftComplex;
    }
}

[[nodiscard]] constexpr FacadeStyle facade_from_bits(std::uint32_t v) noexcept {
    switch (v & 3u) {
    case 0u: return FacadeStyle::Ribbon;
    case 1u: return FacadeStyle::VerticalFins;
    case 2u: return FacadeStyle::AsymmetricCells;
    default: return FacadeStyle::UpperGallery;
    }
}

inline constexpr ArchPalette PAL_VALLEY{
    .front = {11, 22, 44},
    .side = {19, 38, 68},
    .roof = {58, 152, 198},
    .win = {72, 218, 248},
    .alt = {235, 182, 112},
    .snow_cap = false,
};

inline constexpr ArchPalette PAL_COAST{
    .front = {24, 16, 38},
    .side = {42, 24, 50},
    .roof = {155, 76, 94},
    .win = {248, 162, 96},
    .alt = {245, 108, 148},
    .snow_cap = false,
};

inline constexpr ArchPalette PAL_ALPINE{
    .front = {16, 32, 54},
    .side = {28, 52, 78},
    .roof = {96, 174, 208},
    .win = {108, 238, 222},
    .alt = {175, 228, 255},
    .snow_cap = true,
};

struct TierSlot {
    int sx{};
    int hw{};
    int bh{};
    Archetype archetype{};
    bool active{};
    float fog{};
    std::uint32_t seed{};
};

struct PrismDesc {
    int cx{};
    int base_y{};
    int bot_hw{};
    int top_hw{};
    int height{};
    int side{};
    float fog{};
    std::uint32_t seed{};
    FacadeStyle facade{};
    int num_floors{};
    int roof_slant{};
};

struct DomeDesc {
    int cx{};
    int base_y{};
    int rx{};
    int ry{};
    int side{};
    float fog{};
};

struct SkybridgeDesc {
    int x_a{};
    int x_b{};
    int y_mid{};
    int height{};
    float fog{};
};

struct CrownDesc {
    int cx{};
    int top_y{};
    int hw{};
    int spire_h{};
    float fog{};
    std::uint32_t seed{};
};

struct RowSideCtx {
    int row_id{};
    int sy{};
    int br_h{};
    float road_cx{};
    float px_per_u{};
    float fog{};
    BiomeKind biome{};
    int side{};
    DistrictZone zone{};
};

inline void draw_contact_ao(
    Framebuffer& fb, int cx, int base_y, int half_w, float fog
) noexcept {
    if (half_w < 1 || base_y < 0 || base_y >= fb.height()) {
        return;
    }
    int x0 = cx - half_w - 1;
    int x1 = cx + half_w + 1;
    if (x1 < 0 || x0 >= fb.width()) {
        return;
    }
    x0 = max_i(x0, 0);
    x1 = min_i(x1, fb.width() - 1);

    const float a0 = 0.34f * fog;
    const float a1 = 0.18f * fog;
    const bool has_next = (base_y + 1) < fb.height();
    for (int x = x0; x <= x1; ++x) {
        fb.blend_alpha(x, base_y, 0, 4, 12, a0);
        if (has_next) {
            fb.blend_alpha(x, base_y + 1, 0, 4, 12, a1);
        }
    }
}

// Taperable 2-face 3D prism with 4 building-local facade styles.
inline void draw_prism_impl(
    const FrameCtx& c, Framebuffer& fb, const ArchPalette& p,
    int cx, int base_y, int raw_bot_hw, int raw_top_hw, int height,
    int side, float fog, std::uint32_t seed, FacadeStyle facade,
    int num_floors, int roof_slant
) noexcept {
    if (height < 2) {
        return;
    }
    const int bot_hw = max_i(raw_bot_hw, 1);
    const int top_hw = max_i(raw_top_hw, 1);
    const int max_hw = max_i(bot_hw, top_hw);
    const int y0 = base_y - height;
    if (cx + max_hw < 0 || cx - max_hw >= fb.width() || base_y < 0 || y0 >= fb.height()) {
        return;
    }

    const ColorF fog_c = c.fog.to_f();
    const Rgb f_col = lerp_color(fog_c, p.front.to_f(), fog).to_rgb();
    const Rgb s_col = lerp_color(fog_c, p.side.to_f(), fog).to_rgb();
    const Rgb r_col = lerp_color(fog_c, p.roof.to_f(), fog).to_rgb();
    const bool use_alt = ((seed >> 9u) & 3u) == 0u;
    const Rgb w_col = lerp_color(fog_c, (use_alt ? p.alt : p.win).to_f(), fog).to_rgb();
    const Rgb sn_col = lerp_color(fog_c, {188.0f, 224.0f, 244.0f}, fog).to_rgb();

    const int slant_h = (roof_slant != 0 && height >= 8 && top_hw >= 3)
        ? min_i(height / 5, 6)
        : 0;

    const bool has_side_band =
        (height >= 18) && (max_hw >= 5) && (((seed >> 13u) & 3u) == 0u);
    const int sb_y0 = slant_h + height / 6;
    const int sb_y1 = (height * 5) / 6;

    const int y_start = max_i(y0, 0);
    const int y_end = min_i(base_y, fb.height() - 1);

    for (int y = y_start; y <= y_end; ++y) {
        const int dy = y - y0;
        const int hw = max_i(top_hw + ((bot_hw - top_hw) * dy) / height, 1);

        int x0 = cx - hw;
        int x1 = cx + hw;

        if (slant_h > 0 && dy < slant_h) {
            const int trim = ((slant_h - dy) * hw) / (slant_h + 1);
            if (roof_slant > 0) {
                x0 += trim;
            } else {
                x1 -= trim;
            }
            if (x0 > x1) {
                continue;
            }
        }

        if (dy == 0) {
            fb.draw_hline(x0, x1, y, p.snow_cap ? sn_col : r_col);
            continue;
        }

        const int cur_w = x1 - x0;
        int side_w = (cur_w * 2) / 9;
        if (side_w < 1 && cur_w >= 4) {
            side_w = 1;
        }
        const int split_x = (side < 0) ? (x1 - side_w) : (x0 + side_w);

        if (side < 0) {
            fb.draw_hline(x0, split_x, y, f_col);
            if (split_x < x1) {
                fb.draw_hline(split_x + 1, x1, y, s_col);
            }
        } else {
            if (x0 < split_x) {
                fb.draw_hline(x0, split_x - 1, y, s_col);
            }
            fb.draw_hline(split_x, x1, y, f_col);
        }

        if (slant_h > 0 && dy < slant_h) {
            const int ex = (roof_slant > 0) ? x0 : x1;
            fb.put_px(ex, y, p.snow_cap ? sn_col : r_col);
        }

        if (cur_w >= 5) {
            fb.put_px(split_x, y, r_col);
        }

        if (has_side_band && side_w >= 2 && dy >= sb_y0 && dy <= sb_y1) {
            const int bx = (side < 0) ? (split_x + 1 + side_w / 2) : (split_x - 1 - side_w / 2);
            fb.put_px(bx, y, w_col);
        }

        if (facade == FacadeStyle::VerticalFins
            && cur_w >= 5
            && dy >= slant_h + 2
            && dy <= height - 2) {
            const int fx0 = (side < 0) ? (x0 + 1) : (split_x + 1);
            const int fx1 = (side < 0) ? (split_x - 1) : (x1 - 1);
            const int fw = fx1 - fx0;
            if (fw >= 2) {
                fb.put_px(fx0 + fw / 2, y, w_col);
                if (fw >= 8) {
                    fb.put_px(fx0 + fw / 4, y, w_col);
                    fb.put_px(fx0 + (fw * 3) / 4, y, w_col);
                }
            }
        }
    }

    // Building-local horizontal floor details (locked to facade).
    if (facade != FacadeStyle::VerticalFins && num_floors > 1 && height >= 8 && max_hw >= 2) {
        const int end_f = (facade == FacadeStyle::UpperGallery) ? 2 : num_floors;

        for (int f = 1; f < end_f; ++f) {
            const std::uint32_t fh = hash_u32(seed ^ static_cast<std::uint32_t>(f * 31));
            if (facade != FacadeStyle::UpperGallery && (fh & 3u) == 0u) {
                continue;
            }

            const int wy = y0 + (f * height) / num_floors;
            if (wy <= y0 + slant_h + 1 || wy >= base_y - 1) {
                continue;
            }

            const int dy = wy - y0;
            const int hw = top_hw + ((bot_hw - top_hw) * dy) / height;
            if (hw < 2) {
                continue;
            }

            const int x0 = cx - hw;
            const int x1 = cx + hw;
            int side_w = ((x1 - x0) * 2) / 9;
            if (side_w < 1 && (x1 - x0) >= 4) {
                side_w = 1;
            }
            const int split_x = (side < 0) ? (x1 - side_w) : (x0 + side_w);

            const int fx0 = (side < 0) ? (x0 + 2) : (split_x + 2);
            const int fx1 = (side < 0) ? (split_x - 2) : (x1 - 2);
            const int fw = fx1 - fx0 + 1;
            if (fw < 2) {
                continue;
            }

            if (facade == FacadeStyle::Ribbon || facade == FacadeStyle::UpperGallery) {
                fb.draw_hline(fx0, fx1, wy, w_col);
                if (fw >= 7 && facade == FacadeStyle::Ribbon) {
                    fb.put_px(fx0 + fw / 2, wy, f_col);
                }
            } else {
                const int cols = (fw >= 10) ? 4 : ((fw >= 5) ? 3 : 2);
                for (int col = 0; col < cols; ++col) {
                    if (((fh >> static_cast<unsigned>(col + 2)) & 3u) == 0u) {
                        continue;
                    }
                    const int wx0 = fx0 + (col * fw) / cols;
                    const int wx1 = max_i(fx0 + ((col + 1) * fw) / cols - 2, wx0);
                    fb.draw_hline(wx0, wx1, wy, w_col);
                }
            }
        }
    }
}

PW_ALWAYS_INLINE void draw_prism(
    const FrameCtx& c, Framebuffer& fb, const ArchPalette& p, const PrismDesc& d
) noexcept {
    draw_prism_impl(
        c, fb, p, d.cx, d.base_y, d.bot_hw, d.top_hw, d.height,
        d.side, d.fog, d.seed, d.facade, d.num_floors, d.roof_slant
    );
}

inline void draw_dome_impl(
    const FrameCtx& c, Framebuffer& fb, const ArchPalette& p,
    int cx, int base_y, int rx, int ry, int side, float fog
) noexcept {
    if (rx < 2 || ry < 2) {
        return;
    }
    if (cx + rx < 0 || cx - rx >= fb.width()
        || base_y < 0 || base_y - ry >= fb.height()) {
        return;
    }

    const float inv_rx2 = 1.0f / static_cast<float>(rx * rx);
    const float inv_ry2 = 1.0f / static_cast<float>(ry * ry);

    const int dy_min = (base_y >= fb.height()) ? (base_y - (fb.height() - 1)) : 0;
    const int dy_max = min_i(ry, base_y);
    const int dx_min = max_i(-rx, -cx);
    const int dx_max = min_i(rx, fb.width() - 1 - cx);

    const ColorF fog_c = c.fog.to_f();
    const ColorF pf = p.front.to_f();
    const ColorF pr = p.roof.to_f();
    const ColorF pw_c = p.win.to_f();

    for (int dy = dy_min; dy <= dy_max; ++dy) {
        const int y = base_y - dy;
        const float ny = static_cast<float>(dy) / static_cast<float>(ry);
        const float dy2 = static_cast<float>(dy * dy) * inv_ry2;

        for (int dx = dx_min; dx <= dx_max; ++dx) {
            const float d2 = static_cast<float>(dx * dx) * inv_rx2 + dy2;
            if (d2 > 1.0f) {
                continue;
            }

            const float nx = static_cast<float>(dx) / static_cast<float>(rx);
            float lit = (side < 0) ? (nx * 0.45f + 0.50f) : (-nx * 0.45f + 0.50f);
            lit = clamp_f(lit + ny * 0.35f, 0.0f, 1.0f);

            ColorF base = lerp_color(pf, pr, lit * 0.72f);
            if (dy == 1 || (ry >= 7 && dy == ry / 2 && (dx & 1) == 0)) {
                base = lerp_color(base, pw_c, 0.55f);
            } else if (p.snow_cap && ny > 0.72f) {
                base = lerp_color(base, {188.0f, 224.0f, 244.0f}, 0.65f);
            }

            fb.put_px(cx + dx, y, lerp_color(fog_c, base, fog).to_rgb());
        }
    }
}

PW_ALWAYS_INLINE void draw_dome(
    const FrameCtx& c, Framebuffer& fb, const ArchPalette& p, const DomeDesc& d
) noexcept {
    draw_dome_impl(c, fb, p, d.cx, d.base_y, d.rx, d.ry, d.side, d.fog);
}

inline void draw_skybridge_impl(
    const FrameCtx& c, Framebuffer& fb, const ArchPalette& p,
    int x_a, int x_b, int y_mid, int height, float fog
) noexcept {
    if (x_a > x_b) {
        const int tmp = x_a;
        x_a = x_b;
        x_b = tmp;
    }
    const int span = x_b - x_a;
    if (span < 4 || height < 2) {
        return;
    }
    if (x_b < 0 || x_a >= fb.width()) {
        return;
    }

    const int y_top = y_mid - height / 2;
    const int y_bot = y_top + height - 1;
    if (y_bot < 0 || y_top >= fb.height()) {
        return;
    }

    const ColorF fog_c = c.fog.to_f();
    const Rgb top_c = lerp_color(
        fog_c, p.snow_cap ? ColorF{185.0f, 222.0f, 242.0f} : p.roof.to_f(), fog
    ).to_rgb();
    const Rgb hull_c = lerp_color(fog_c, p.front.to_f() * 0.85f, fog).to_rgb();
    const Rgb gls_c = lerp_color(
        fog_c, lerp_color(p.side.to_f(), p.win.to_f(), 0.78f), fog
    ).to_rgb();

    fb.draw_hline(x_a, x_b, y_top, top_c);
    if (y_bot > y_top) {
        fb.draw_hline(x_a, x_b, y_bot, hull_c);
    }

    const int rib_count = (span >= 20) ? 5 : ((span >= 10) ? 3 : 2);
    for (int y = y_top + 1; y < y_bot; ++y) {
        fb.draw_hline(x_a, x_b, y, gls_c);
        for (int r = 1; r < rib_count; ++r) {
            const int rx = x_a + (r * span) / rib_count;
            fb.put_px(rx, y, hull_c);
        }
    }

    if (y_bot + 1 < fb.height()) {
        const int sx0 = max_i(x_a, 0);
        const int sx1 = min_i(x_b, fb.width() - 1);
        const float sa = 0.22f * fog;
        for (int x = sx0; x <= sx1; ++x) {
            fb.blend_alpha(x, y_bot + 1, 0, 4, 12, sa);
        }
    }
}

PW_ALWAYS_INLINE void draw_skybridge(
    const FrameCtx& c, Framebuffer& fb, const ArchPalette& p, const SkybridgeDesc& d
) noexcept {
    draw_skybridge_impl(c, fb, p, d.x_a, d.x_b, d.y_mid, d.height, d.fog);
}

inline void draw_crown_impl(
    const FrameCtx& c, Framebuffer& fb, const ArchPalette& p,
    int cx, int top_y, int hw, int spire_h, float fog, std::uint32_t seed
) noexcept {
    if (spire_h < 2) {
        return;
    }
    const Rgb m = lerp_color(c.fog.to_f(), p.roof.to_f() * 0.85f, fog).to_rgb();
    const Rgb alt_glow = (p.alt.to_f() * 0.55f * fog).to_rgb();

    const std::uint32_t kind = (seed >> 11u) & 3u;
    if (kind == 0u && hw >= 3) {
        const int span = hw / 2;
        for (int k = 0; k < 2; ++k) {
            const int sx = cx + (k == 0 ? -span : span);
            const int sh = (k == 1) ? max_i((spire_h * 3) / 4, 2) : max_i(spire_h, 2);
            for (int my = 1; my <= sh; ++my) {
                fb.put_px(sx, top_y - my, m);
            }
            fb.blend_add(sx, top_y - sh - 1, alt_glow);
        }
    } else if (kind == 1u && hw >= 3) {
        const int dw = (hw > 6) ? 5 : (hw - 1);
        fb.draw_hline(cx - dw, cx + dw, top_y - 1, m);
        const Rgb win_glow = (p.win.to_f() * 0.50f * fog).to_rgb();
        fb.blend_add(cx - dw, top_y - 2, win_glow);
        fb.blend_add(cx + dw, top_y - 2, win_glow);
    } else {
        for (int my = 1; my <= spire_h; ++my) {
            fb.put_px(cx, top_y - my, m);
        }
        if (spire_h >= 5) {
            const int cy = top_y - (spire_h * 2) / 3;
            fb.draw_hline(cx - 1, cx + 1, cy, m);
        }
        fb.blend_add(cx, top_y - spire_h - 1, alt_glow);
    }
}

PW_ALWAYS_INLINE void draw_crown(
    const FrameCtx& c, Framebuffer& fb, const ArchPalette& p, const CrownDesc& d
) noexcept {
    draw_crown_impl(c, fb, p, d.cx, d.top_y, d.hw, d.spire_h, d.fog, d.seed);
}

inline void draw_kitbash_building(
    const FrameCtx& c, Framebuffer& fb, const ArchPalette& pal,
    const RowSideCtx& rc, const TierSlot& sl, int tier
) noexcept {
    const int sx = sl.sx;
    const int hw = sl.hw;
    const int bh = sl.bh;
    const int sy = rc.sy;
    const int side = rc.side;
    const float fog = sl.fog;
    const std::uint32_t seed = sl.seed;
    const std::uint32_t h0 = hash_u32(seed);
    const FacadeStyle facade = facade_from_bits(h0 >> 2u);

    draw_contact_ao(fb, sx, sy, hw, fog);

    switch (sl.archetype) {
    case Archetype::SteppedSkyscraper: {
        const int slant = (((h0 >> 8u) & 3u) == 0u) ? side : 0;
        const int floors = (tier == 0) ? 4 : ((tier == 1) ? 7 : 10);
        draw_prism(c, fb, pal, {
            .cx = sx, .base_y = sy, .bot_hw = hw, .top_hw = hw, .height = bh,
            .side = side, .fog = fog, .seed = seed, .facade = facade,
            .num_floors = floors, .roof_slant = slant,
        });
        if (bh >= 10 && hw >= 3) {
            const int ch = bh / 4;
            const int cw = (hw * 3) / 5;
            draw_prism(c, fb, pal, {
                .cx = sx, .base_y = sy - bh, .bot_hw = cw, .top_hw = cw, .height = ch,
                .side = side, .fog = fog, .seed = seed + 5u, .facade = FacadeStyle::UpperGallery,
                .num_floors = 3, .roof_slant = 0,
            });
            if (tier >= 1 && (((h0 >> 10u) & 1u) != 0u)) {
                draw_crown(c, fb, pal, {
                    .cx = sx, .top_y = sy - bh - ch, .hw = cw,
                    .spire_h = ch / 2 + 2, .fog = fog, .seed = seed,
                });
            }
        }
        break;
    }
    case Archetype::TaperedArcology: {
        const int taper = (rc.biome == BiomeKind::Alpine) ? 45 : 60;
        const int top_hw = max_i((hw * taper) / 100, 1);
        const int floors = (tier == 0) ? 4 : ((tier == 1) ? 7 : 9);
        draw_prism(c, fb, pal, {
            .cx = sx, .base_y = sy, .bot_hw = hw, .top_hw = top_hw, .height = bh,
            .side = side, .fog = fog, .seed = seed, .facade = facade,
            .num_floors = floors, .roof_slant = 0,
        });
        if (bh >= 12 && top_hw >= 2) {
            const int ch = bh / 6;
            draw_prism(c, fb, pal, {
                .cx = sx, .base_y = sy - bh, .bot_hw = top_hw, .top_hw = top_hw, .height = ch,
                .side = side, .fog = fog, .seed = seed + 6u, .facade = FacadeStyle::UpperGallery,
                .num_floors = 2, .roof_slant = 0,
            });
            draw_crown(c, fb, pal, {
                .cx = sx, .top_y = sy - bh - ch, .hw = top_hw,
                .spire_h = ch + 2, .fog = fog, .seed = seed + 3u,
            });
        }
        break;
    }
    case Archetype::CantileverTower: {
        const int shaft_h = (bh * 3) / 5;
        const int shaft_w = max_i((hw * 2) / 3, 1);
        draw_prism(c, fb, pal, {
            .cx = sx, .base_y = sy, .bot_hw = shaft_w, .top_hw = shaft_w, .height = shaft_h,
            .side = side, .fog = fog, .seed = seed, .facade = FacadeStyle::VerticalFins,
            .num_floors = 5, .roof_slant = 0,
        });
        const int head_h = bh - shaft_h;
        const int head_top = max_i((hw * 9) / 10, shaft_w);
        draw_prism(c, fb, pal, {
            .cx = sx, .base_y = sy - shaft_h, .bot_hw = shaft_w, .top_hw = head_top,
            .height = head_h, .side = side, .fog = fog, .seed = seed + 7u,
            .facade = FacadeStyle::Ribbon, .num_floors = 4, .roof_slant = side,
        });
        if (tier >= 1 && head_h >= 6) {
            draw_crown(c, fb, pal, {
                .cx = sx, .top_y = sy - bh, .hw = head_top,
                .spire_h = bh / 7 + 1, .fog = fog, .seed = seed + 19u,
            });
        }
        break;
    }
    case Archetype::DomePavilion: {
        const int pod_h = max_i((bh * 3) / 5, 3);
        draw_prism(c, fb, pal, {
            .cx = sx, .base_y = sy, .bot_hw = hw, .top_hw = (hw * 9) / 10, .height = pod_h,
            .side = side, .fog = fog, .seed = seed, .facade = FacadeStyle::Ribbon,
            .num_floors = 4, .roof_slant = 0,
        });
        const int rx = (hw * 7) / 10;
        const int ry = min_i(bh - pod_h, rx + 2);
        if (rx >= 2 && ry >= 2) {
            draw_dome(c, fb, pal, {
                .cx = sx, .base_y = sy - pod_h, .rx = rx, .ry = ry, .side = side, .fog = fog,
            });
        }
        break;
    }
    case Archetype::TwinShaftComplex: {
        const int pod_h = max_i(bh / 3, 3);
        draw_prism(c, fb, pal, {
            .cx = sx, .base_y = sy, .bot_hw = hw, .top_hw = hw, .height = pod_h,
            .side = side, .fog = fog, .seed = seed, .facade = FacadeStyle::Ribbon,
            .num_floors = 3, .roof_slant = 0,
        });
        if (hw >= 3) {
            const int tw = max_i((hw * 3) / 8, 1);
            const int off = hw - tw;
            const int h_a = bh - pod_h;
            const int h_b = (h_a * 4) / 5;
            draw_prism(c, fb, pal, {
                .cx = sx - off, .base_y = sy - pod_h, .bot_hw = tw, .top_hw = tw, .height = h_a,
                .side = side, .fog = fog, .seed = seed + 11u, .facade = facade,
                .num_floors = 6, .roof_slant = 0,
            });
            draw_prism(c, fb, pal, {
                .cx = sx + off, .base_y = sy - pod_h, .bot_hw = tw, .top_hw = tw, .height = h_b,
                .side = side, .fog = fog, .seed = seed + 13u, .facade = facade,
                .num_floors = 5, .roof_slant = 0,
            });
            if (h_b >= 8 && off >= 3) {
                const int br_h = clamp_i(h_b / 8, 2, 4);
                const int br_y = sy - pod_h - (h_b * 3) / 5;
                draw_skybridge(c, fb, pal, {
                    .x_a = sx - off + tw, .x_b = sx + off - tw,
                    .y_mid = br_y, .height = br_h, .fog = fog,
                });
            }
            if (tier >= 1 && h_a >= 10) {
                draw_crown(c, fb, pal, {
                    .cx = sx - off, .top_y = sy - pod_h - h_a, .hw = tw,
                    .spire_h = h_a / 5, .fog = fog, .seed = seed + 23u,
                });
            }
        }
        break;
    }
    }
}

[[nodiscard]] inline TierSlot build_tier_slot(const RowSideCtx& rc, int tier) noexcept {
    const std::uint32_t seed =
        static_cast<std::uint32_t>(rc.row_id * 29 + tier * 7 + (rc.side < 0 ? 3 : 17));
    const std::uint32_t h0 = hash_u32(seed);
    const std::uint32_t occ = h0 & 7u;

    if (tier == 0 || tier == 2) {
        if (rc.zone == DistrictZone::CivicCampus && occ < 3u) return {};
        if (rc.zone != DistrictZone::CivicCampus && occ < 2u) return {};
    } else {
        if (rc.zone == DistrictZone::Downtown && occ == 0u) return {};
        if (rc.zone != DistrictZone::Downtown && occ < 2u) return {};
    }

    Archetype archetype = archetype_from_rem5((h0 >> 4u) % 5u);
    if (rc.zone == DistrictZone::CivicCampus && ((h0 & 1u) != 0u)) {
        archetype = Archetype::DomePavilion;
    }
    if (rc.zone == DistrictZone::Industrial && archetype == Archetype::DomePavilion) {
        archetype = Archetype::TaperedArcology;
    }
    if (rc.biome == BiomeKind::Coast && tier == 0) {
        archetype = Archetype::DomePavilion;
    }
    if (rc.biome == BiomeKind::Alpine && archetype == Archetype::TwinShaftComplex) {
        archetype = Archetype::TaperedArcology;
    }

    float w_u = 0.0f;
    float h_u = 0.0f;
    if (tier == 0) {
        w_u = 0.38f + hash_f(seed + 2u) * 0.20f;
        h_u = (rc.zone == DistrictZone::Downtown ? 0.72f : 0.52f) + hash_f(seed + 3u) * 0.55f;
    } else if (tier == 1) {
        w_u = 0.48f + hash_f(seed + 2u) * 0.30f;
        h_u = (rc.zone == DistrictZone::CivicCampus ? 1.15f : 1.55f) + hash_f(seed + 3u) * 1.25f;
    } else {
        w_u = 0.78f + hash_f(seed + 2u) * 0.52f;
        h_u = (rc.zone == DistrictZone::CivicCampus ? 2.05f : 2.65f) + hash_f(seed + 3u) * 1.95f;
    }
    if (rc.biome == BiomeKind::Coast) {
        h_u *= 0.82f;
    }

    const int hw = max_i(static_cast<int>(w_u * rc.px_per_u), 1);
    const int bh = static_cast<int>(h_u * rc.px_per_u);
    if (bh < 3) {
        return {};
    }

    const float lat_min = (tier == 0) ? 1.92f : ((tier == 1) ? 3.18f : 5.05f);
    const float lat_rng = (tier == 0) ? 0.28f : ((tier == 1) ? 0.68f : 1.65f);
    const float fog_scale = (tier == 0) ? 1.0f : ((tier == 1) ? 0.89f : 0.74f);
    const float lateral = lat_min + hash_f(seed + 1u) * lat_rng;

    return TierSlot{
        .sx = static_cast<int>(rc.road_cx + static_cast<float>(rc.side) * lateral * rc.px_per_u),
        .hw = hw,
        .bh = bh,
        .archetype = archetype,
        .active = true,
        .fog = rc.fog * fog_scale,
        .seed = seed,
    };
}

inline void maybe_draw_inter_tier_bridge(
    const FrameCtx& c, Framebuffer& fb, const ArchPalette& pal,
    const RowSideCtx& rc, const TierSlot& outer, const TierSlot& inner, int outer_tier
) noexcept {
    if (!outer.active || !inner.active || rc.br_h < 2) {
        return;
    }
    const std::uint32_t bh_hash = hash_u32(outer.seed ^ 0x51A7u);
    const bool want_bridge = (outer_tier == 2)
        ? ((rc.zone == DistrictZone::Downtown || rc.biome == BiomeKind::Alpine)
           && ((bh_hash & 3u) == 0u))
        : ((rc.zone != DistrictZone::CivicCampus || rc.biome == BiomeKind::Alpine)
           && ((bh_hash & 1u) == 0u));
    if (!want_bridge) {
        return;
    }
    const int min_h = min_i(outer.bh, inner.bh);
    if (min_h >= 10) {
        draw_skybridge(c, fb, pal, {
            .x_a = outer.sx - rc.side * (outer.hw / 4),
            .x_b = inner.sx,
            .y_mid = rc.sy - (min_h * 58) / 100,
            .height = rc.br_h,
            .fog = 0.5f * (outer.fog + inner.fog),
        });
    }
}

} // namespace detail

// Layer 9: depth-sorted urban blocks locked to their birth-time biome and district.
inline void draw_urban_blocks(const FrameCtx& c, Framebuffer& fb) noexcept {
    const float travel = c.journey_t * TRAVEL_SPEED;
    const int base_row = floor_i(travel / BLOCK_SPACING);
    const float depth_k = DEPTH_BASE * c.cam_scale;
    const float x_k = BLOCK_X_SCALE / c.cam_scale;

    for (int i = NUM_BLOCK_ROWS - 1; i >= 0; --i) {
        const int row_id = base_row + i;
        if (row_id < 7) {
            continue;
        }

        const float z = static_cast<float>(row_id) * BLOCK_SPACING - travel + 0.55f;
        if (z < 0.34f) {
            continue;
        }

        const float dy = depth_k / z;
        const int sy = c.horizon + static_cast<int>(dy);
        if (sy <= c.horizon + 1 || sy >= c.h + 44) {
            continue;
        }

        const float norm_y = clamp_f(dy / c.ground_h, 0.0f, 1.0f);
        const float road_cx = c.road_center_x(1.0f - norm_y);
        const float px_per_u = dy * x_k;
        const float fog = depth_fog(z * c.w_scale);
        if (fog < 0.025f) {
            continue;
        }

        // Lock scene and urban district at row birth time.
        const float row_t = static_cast<float>(row_id) * (BLOCK_SPACING / TRAVEL_SPEED);
        const BiomeWeights rw = BiomeWeights::at(row_t);

        const BiomeKind biome = (rw.coast > 0.50f)
            ? BiomeKind::Coast
            : ((rw.alpine > 0.50f) ? BiomeKind::Alpine : BiomeKind::Valley);
        const ArchPalette& pal = (biome == BiomeKind::Coast)
            ? detail::PAL_COAST
            : ((biome == BiomeKind::Alpine) ? detail::PAL_ALPINE : detail::PAL_VALLEY);

        const int district_id = floor_i(static_cast<float>(row_id) / 6.0f);
        const int br_h = min_i(static_cast<int>(0.16f * px_per_u), 5);

        for (int side = -1; side <= 1; side += 2) {
            if (side > 0 && rw.coast > 0.30f) {
                continue;
            }

            const std::uint32_t dist_h =
                hash_u32(static_cast<std::uint32_t>(district_id * 97 + (side < 0 ? 13 : 29)));
            const detail::RowSideCtx rc{
                .row_id = row_id,
                .sy = sy,
                .br_h = br_h,
                .road_cx = road_cx,
                .px_per_u = px_per_u,
                .fog = fog,
                .biome = biome,
                .side = side,
                .zone = detail::zone_from_rem3(dist_h % 3u),
            };

            // Precompute all 3 lateral tiers cleanly in a fixed array.
            detail::TierSlot slots[3];
            for (int t = 0; t < 3; ++t) {
                slots[t] = detail::build_tier_slot(rc, t);
            }

            // Draw outer-to-inner: tier 2 -> bridge -> tier 1 -> bridge -> tier 0.
            for (int t = 2; t >= 0; --t) {
                if (slots[t].active) {
                    detail::draw_kitbash_building(c, fb, pal, rc, slots[t], t);
                }
                if (t > 0) {
                    detail::maybe_draw_inter_tier_bridge(c, fb, pal, rc, slots[t], slots[t - 1], t);
                }
            }
        }
    }
}

} // namespace pw::layers
