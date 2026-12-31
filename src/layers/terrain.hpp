#pragma once

// Terrain rendering layers (6 and 8): parallax mountain silhouettes (far + near
// ridges with Alpine snowcaps) and curving perspective ground (intro cyber grid
// -> synchronized urban street grid + Sunset Coast shimmering ocean).

#include "../color.hpp"
#include "../config.hpp"
#include "../fb.hpp"
#include "../math.hpp"
#include "../scene.hpp"

namespace pw::layers {

namespace detail {

// Compact .rodata ridge specification using Rgb8 triples.
struct RidgeStyle {
    float snow_lo{};
    float snow_hi{};
    float snow_mult{};
    Rgb8 snow{};
    Rgb8 val0{};
    Rgb8 valk{};
    Rgb8 cst0{};
    Rgb8 cstk{};
    Rgb8 alp0{};
    Rgb8 alpk{};
};

inline constexpr RidgeStyle FAR_RIDGE{
    .snow_lo = 0.18f, .snow_hi = 0.45f, .snow_mult = 1.0f,
    .snow = {175, 215, 235},
    .val0 = {4, 26, 54}, .valk = {6, 24, 36},
    .cst0 = {24, 18, 46}, .cstk = {16, 14, 24},
    .alp0 = {16, 34, 64}, .alpk = {14, 24, 34},
};

inline constexpr RidgeStyle NEAR_RIDGE{
    .snow_lo = 0.12f, .snow_hi = 0.32f, .snow_mult = 0.8f,
    .snow = {150, 198, 224},
    .val0 = {3, 18, 34}, .valk = {4, 14, 22},
    .cst0 = {16, 12, 30}, .cstk = {10, 10, 16},
    .alp0 = {10, 24, 46}, .alpk = {10, 18, 24},
};

struct RidgeColors {
    float snow_lo{};
    float snow_hi{};
    float snow_mult{};
    ColorF snow{};
    ColorF c0{};
    ColorF ck{};

    [[nodiscard]] static constexpr RidgeColors from_style(
        const FrameCtx& c, const RidgeStyle& st
    ) noexcept {
        return {
            .snow_lo = st.snow_lo,
            .snow_hi = st.snow_hi,
            .snow_mult = st.snow_mult,
            .snow = st.snow.to_f(),
            .c0 = c.scene_mix_color(st.val0.to_f(), st.cst0.to_f(), st.alp0.to_f()),
            .ck = c.scene_mix_color(st.valk.to_f(), st.cstk.to_f(), st.alpk.to_f()),
        };
    }
};

inline void draw_mountain_span(
    const FrameCtx& c, Framebuffer& fb, int x, int top_y, int y_end, float denom,
    const RidgeColors& rc
) noexcept {
    const int y_start = max_i(top_y, 0);
    const int y_stop = min_i(y_end, c.h - 1);
    if (y_start > y_stop) {
        return;
    }

    const float inv_denom = 1.0f / denom;
    const float snow_k = c.weights.alpine * rc.snow_mult;
    const bool has_snow = snow_k > 0.005f;

    // Direct 2D [y, x] access: eliminates for_each_col_px closure overhead.
    for (int y = y_start; y <= y_stop; ++y) {
        const float k = static_cast<float>(y - top_y) * inv_denom;
        ColorF col = rc.c0 + rc.ck * k;
        if (has_snow) {
            const float snow = snow_k * (1.0f - smoothstep(rc.snow_lo, rc.snow_hi, k));
            col = lerp_color(col, rc.snow, snow);
        }
        fb[y, x] = Abgr::from_scanned_rgb(col.to_rgb(), scan_factor(y)).value;
    }
}

} // namespace detail

// Layer 6: two parallax mountain ridges with Alpine snowcaps and Coast right-side masking.
inline void draw_mountains(const FrameCtx& c, Framebuffer& fb) noexcept {
    if (c.world_vis <= 0.001f) {
        return;
    }

    const auto far_col = detail::RidgeColors::from_style(c, detail::FAR_RIDGE);
    const auto near_col = detail::RidgeColors::from_style(c, detail::NEAR_RIDGE);

    const float alp_far_boost = 1.0f + c.weights.alpine * 0.55f;
    const float alp_near_boost = 1.0f + c.weights.alpine * 0.35f;
    const float m_h_scale = lerp_f(1.0f, c.sky_scale, 0.35f);
    const float coast_lo = static_cast<float>(c.w) * 0.34375f;
    const float coast_hi = static_cast<float>(c.w) * 0.625f;

    for (int x = 0; x < c.w; ++x) {
        const float coast_mask =
            1.0f - c.weights.coast * smoothstep(coast_lo, coast_hi, static_cast<float>(x));
        const float m_scale = c.world_vis * coast_mask * m_h_scale;
        if (m_scale <= 0.02f) {
            continue;
        }

        const float fx = static_cast<float>(x) * 0.022f + c.curve_drift * 0.45f;
        const float h_far = max_f(
            (9.0f + fast_sin(fx * 1.1f) * 6.0f + fast_sin(fx * 2.7f + 1.3f) * 3.5f
             + fast_sin(fx * 5.3f + 0.4f) * 1.5f) * alp_far_boost,
            2.0f
        );
        const int top_far = c.horizon - static_cast<int>(h_far * m_scale);

        const float nx = static_cast<float>(x) * 0.036f + c.curve_drift * 0.95f + 2.1f;
        const float h_near = max_f(
            (5.5f + fast_sin(nx * 1.3f) * 4.2f + fast_sin(nx * 3.1f + 2.0f) * 2.2f)
                * alp_near_boost,
            1.5f
        );
        const int top_near = c.horizon - static_cast<int>(h_near * m_scale);

        // Draw only the visible upper portion of the far ridge (no overdraw).
        const int far_end = min_i(top_near - 1, c.horizon);
        detail::draw_mountain_span(c, fb, x, top_far, far_end, h_far * m_scale + 1.0f, far_col);
        detail::draw_mountain_span(c, fb, x, top_near, c.horizon, h_near * m_scale + 1.0f, near_col);
    }
}

// Layer 8: curving perspective ground morphing from intro cyber grid into a
// synchronized urban street grid and Sunset Coast shimmering ocean.
inline void draw_ground(const FrameCtx& c, Framebuffer& fb) noexcept {
    const float sway = fast_sin(c.t * 0.4f) * 1.4f * (1.0f - c.world_vis);
    const float travel = c.journey_t * TRAVEL_SPEED;

    const ColorF hg_pal = c.scene_mix_color(
        {22.0f, 95.0f, 145.0f}, {85.0f, 46.0f, 54.0f}, {32.0f, 95.0f, 145.0f}
    );
    const ColorF edge_tint = c.scene_mix_color(
        {24.0f, 155.0f, 195.0f}, {185.0f, 115.0f, 95.0f}, {95.0f, 215.0f, 245.0f}
    );
    const ColorF dash_tint = c.scene_mix_color(
        {18.0f, 110.0f, 150.0f}, {140.0f, 90.0f, 80.0f}, {70.0f, 165.0f, 200.0f}
    );

    const bool blend_cyber = c.world_vis < 1.0f;
    const bool has_coast = c.weights.coast > 0.0f;
    const float depth_k = DEPTH_BASE * c.cam_scale;
    const float hglow_k = 0.20f * (BASE_GROUND_H / c.ground_h);
    const float inv_gnd_h = 1.0f / c.ground_h;
    const float inv_ws2 = 1.0f / (c.w_scale * c.w_scale);
    const float rip_amp = 7.0f * c.w_scale;
    const float ocean_t = c.t * 2.4f;

    for (int y = c.horizon + 1; y < c.h; ++y) {
        const float dy = static_cast<float>(y - c.horizon);
        const float norm_y = dy * inv_gnd_h;
        const float inv_y = 1.0f - norm_y;
        const float depth = depth_k / dy;
        const float fog = depth_fog(depth * c.w_scale);
        const float hglow = 1.0f / (1.0f + dy * hglow_k);

        const float road_cx = c.road_center_x(inv_y);

        const float gz = depth + travel;
        const int cz = floor_i(gz);
        const float fz = gz - static_cast<float>(cz);
        const bool z_line = fz < 0.08f || fz > 0.92f;
        const bool band = (floor_i(gz * 0.65f) & 1) != 0;

        // Cross-street coordinates synchronized with draw_urban_blocks().
        const float block_f = (gz - 0.55f) * (1.0f / BLOCK_SPACING);
        const int block_row = floor_i(block_f);
        const float block_frac = block_f - static_cast<float>(block_row);
        const int dist_mod = rem_euclid(block_row + 1, 6);
        const bool is_cross_major = (dist_mod == 0) && block_frac > 0.36f && block_frac < 0.72f;
        const bool is_cross_minor =
            !is_cross_major && ((block_row & 1) == 0) && block_frac > 0.45f && block_frac < 0.63f;
        const bool is_cross_road = is_cross_major || is_cross_minor;
        const bool is_cross_mark = is_cross_major && block_frac > 0.52f && block_frac < 0.56f;

        const ColorF road = band
            ? c.scene_mix_color({10.0f, 24.0f, 44.0f}, {24.0f, 20.0f, 38.0f}, {26.0f, 42.0f, 64.0f})
            : c.scene_mix_color({8.0f, 20.0f, 38.0f}, {20.0f, 17.0f, 33.0f}, {22.0f, 36.0f, 56.0f});

        const ColorF st = band
            ? c.scene_mix_color({7.0f, 18.0f, 35.0f}, {20.0f, 16.0f, 32.0f}, {24.0f, 40.0f, 62.0f})
            : c.scene_mix_color({5.0f, 15.0f, 30.0f}, {17.0f, 13.0f, 28.0f}, {20.0f, 35.0f, 54.0f});

        const ColorF sw = band
            ? c.scene_mix_color({16.0f, 36.0f, 58.0f}, {44.0f, 30.0f, 48.0f}, {68.0f, 98.0f, 128.0f})
            : c.scene_mix_color({13.0f, 30.0f, 50.0f}, {38.0f, 25.0f, 42.0f}, {58.0f, 86.0f, 114.0f});

        const ColorF lot = band
            ? c.scene_mix_color({11.0f, 28.0f, 46.0f}, {36.0f, 26.0f, 42.0f}, {88.0f, 124.0f, 156.0f})
            : c.scene_mix_color({9.0f, 23.0f, 40.0f}, {30.0f, 21.0f, 35.0f}, {76.0f, 108.0f, 140.0f});

        const ColorF edge = edge_tint * fog;
        const ColorF dash = dash_tint * fog;
        const ColorF curb = dash * 0.25f;
        const ColorF lane = dash * 0.42f;
        const ColorF cyb{20.0f * fog, 165.0f * fog, 225.0f * fog};

        const float wave_row = has_coast ? fast_sin(depth * 2.4f - c.t * 2.2f) : 0.0f;
        const float foam = 0.6f + 0.4f * wave_row;
        const ColorF foam_col{65.0f + foam * 55.0f, 75.0f + foam * 65.0f, 95.0f + foam * 65.0f};
        const float ocean_phase = depth * 2.1f - ocean_t;

        const Rgb hg_add = (hg_pal * hglow).to_rgb();

        const float sun_spec_k = (0.0022f + norm_y * 0.004f) * inv_ws2;
        const float wx_step = depth * GROUND_X_SCALE;
        float wx = -road_cx * wx_step + sway;

        const int scan = scan_factor(y);
        const auto& brow = BAYER[y & 3];
        const int bh[4] = {
            ((static_cast<int>(brow[0]) + 8) >> 1) - 4,
            ((static_cast<int>(brow[1]) + 8) >> 1) - 4,
            ((static_cast<int>(brow[2]) + 8) >> 1) - 4,
            ((static_cast<int>(brow[3]) + 8) >> 1) - 4,
        };

        auto row = fb.row(y);
        for (int x = 0; x < c.w; ++x) {
            const float awx = abs_f(wx);
            ColorF s{};

            if (awx < 1.15f) {
                s = road;
                if (awx > 1.02f) {
                    s += edge;
                } else if (awx < 0.055f && band) {
                    s += dash;
                }
            } else {
                if (awx < 1.38f) {
                    s = sw;
                    if (awx < 1.20f) {
                        s += curb;
                    }
                } else {
                    const bool is_par_road =
                        awx < 1.60f || (awx > 2.52f && awx < 2.82f) || (awx > 4.28f && awx < 4.62f);
                    if (is_par_road || is_cross_road) {
                        s = st;
                        const bool par_dash =
                            band && ((awx > 2.64f && awx < 2.70f) || (awx > 4.42f && awx < 4.48f));
                        const bool cross_dash =
                            is_cross_mark && !is_par_road && ((static_cast<int>(awx * 3.0f) & 1) == 0);
                        if (par_dash || cross_dash) {
                            s += lane;
                        }
                    } else {
                        s = lot;
                    }
                }

                // On Sunset Coast right side, blend smoothly into shoreline foam & ocean.
                if (has_coast && wx > 0.0f) {
                    ColorF cs{};
                    if (wx < 1.38f) {
                        cs = foam_col;
                    } else {
                        const float rip = fast_sin(wx * 1.9f + ocean_phase);
                        const float sun_dx = (static_cast<float>(x) - c.sun_x) + rip * rip_amp;
                        const float sun_spec = 1.0f / (1.0f + sun_dx * sun_dx * sun_spec_k);
                        const float sparkle = (rip > 0.35f) ? ((rip - 0.35f) * 1.4f) : 0.0f;
                        const float rip_norm = rip * 0.5f + 0.5f;
                        cs = {
                            10.0f + sun_spec * (165.0f + sparkle * 65.0f),
                            22.0f + sun_spec * (85.0f + sparkle * 50.0f) + rip_norm * 8.0f,
                            54.0f + sun_spec * 45.0f + rip_norm * 18.0f,
                        };
                    }
                    s = lerp_color(s, cs, c.weights.coast);
                }
            }

            Rgb b{};
            if (blend_cyber) {
                const int cx = floor_i(wx);
                const float fx = wx - static_cast<float>(cx);
                const bool x_line = fx < 0.075f || fx > 0.925f;
                const bool checker = ((cx + cz) & 1) != 0;

                ColorF cr = checker ? ColorF{3.0f, 18.0f, 46.0f} : ColorF{1.0f, 11.0f, 30.0f};
                if (x_line || z_line) {
                    cr += cyb;
                }
                b = lerp_color(cr, s, c.world_vis).to_rgb() + hg_add;
            } else {
                b = s.to_rgb() + hg_add;
            }

            row[static_cast<std::size_t>(x)] = Abgr::from_scanned_rgb(b + bh[x & 3], scan).value;
            wx += wx_step;
        }
    }
}

} // namespace pw::layers
