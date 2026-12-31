#pragma once

// Sky rendering layers (1-5): biome-blended sky gradient + Amiga copperbars,
// 3D starfield + shooting stars, Alpine aurora curtains, Sunset Coast disk,
// and stratified two-plane parallax clouds.

#include "../color.hpp"
#include "../config.hpp"
#include "../fb.hpp"
#include "../math.hpp"
#include "../scene.hpp"

namespace pw::layers {

namespace detail {

struct CopperBar {
    float y{};
    Rgb8 color{};
};

struct CloudPuff {
    int cx{};
    int cy{};
    int rx{};
    int ry{};
    Rgb top{};
    Rgb bot{};
    float alpha{};
};

inline void draw_shooting_stars(const FrameCtx& c, Framebuffer& fb, float vis) noexcept {
    if (vis <= 0.05f) {
        return;
    }

    constexpr float PERIOD = 7.5f;
    const int idx = floor_i(c.t / PERIOD);
    const float local_t = c.t - static_cast<float>(idx) * PERIOD;
    if (local_t > 0.85f) {
        return;
    }

    const float u = local_t / 0.85f;
    const float fade = fast_sin(u * PI) * vis;
    if (fade <= 0.01f) {
        return;
    }

    const std::uint32_t seed = static_cast<std::uint32_t>(idx + 11) * 19u;
    const float x0 = (50.0f + hash_f(seed) * 210.0f) * c.w_scale;
    const float y0 = (10.0f + hash_f(seed + 1u) * 26.0f) * c.sky_scale;
    const float dir = ((hash_u32(seed + 2u) & 1u) != 0u) ? 1.0f : -1.0f;

    const float head_x = x0 + dir * u * 54.0f * c.w_scale;
    const float head_y = y0 + u * 22.0f * c.sky_scale;

    for (int s = 0; s < 14; ++s) {
        const float sf = 1.0f - static_cast<float>(s) / 14.0f;
        const int px = static_cast<int>(head_x - dir * static_cast<float>(s) * 1.4f);
        const int py = static_cast<int>(head_y - static_cast<float>(s) * 0.57f);
        if (py >= c.horizon - 8) {
            continue;
        }

        const float k = sf * sf * fade;
        fb.blend_add(
            px,
            py,
            static_cast<int>(160.0f * k),
            static_cast<int>(225.0f * k),
            static_cast<int>(255.0f * k)
        );
    }
}

inline void draw_cloud_puff_impl(
    const FrameCtx& c, Framebuffer& fb,
    int cx, int cy, int rx, int ry, float alpha,
    int tr, int tg, int tb, int br, int bg, int bb
) noexcept {
    if (cx + rx < 0 || cx - rx >= c.w || cy + ry < 0 || cy - ry >= c.horizon) {
        return;
    }

    const float inv_rx2 = 1.0f / static_cast<float>(rx * rx);
    const float inv_ry2 = 1.0f / static_cast<float>(ry * ry);

    const int dy_min = (cy - ry < 0) ? -cy : -ry;
    const int dy_max = (cy + ry >= c.horizon - 2) ? (c.horizon - 3 - cy) : ry;
    const int dx_min = (cx - rx < 0) ? -cx : -rx;
    const int dx_max = (cx + rx >= c.w) ? (c.w - 1 - cx) : rx;

    const ColorF top_f{static_cast<float>(tr), static_cast<float>(tg), static_cast<float>(tb)};
    const ColorF bot_f{static_cast<float>(br), static_cast<float>(bg), static_cast<float>(bb)};

    for (int dy = dy_min; dy <= dy_max; ++dy) {
        const int y = cy + dy;
        const float ny = static_cast<float>(dy + ry) / static_cast<float>(ry * 2 + 1);
        const float ny2 = ny * ny;
        const float dy2 = static_cast<float>(dy * dy) * inv_ry2;

        // Vertical gradient: shadowed upper body -> horizon-lit underside.
        const Rgb col = lerp_color(top_f, bot_f, ny2).to_rgb();

        for (int dx = dx_min; dx <= dx_max; ++dx) {
            const float d2 = static_cast<float>(dx * dx) * inv_rx2 + dy2;
            if (d2 >= 1.0f) {
                continue;
            }
            const float a = alpha * clamp_f((1.0f - d2) * 1.65f, 0.0f, 1.0f);
            fb.blend_alpha(cx + dx, y, col, a);
        }
    }
}

PW_ALWAYS_INLINE void draw_cloud_puff(
    const FrameCtx& c, Framebuffer& fb, const CloudPuff& p
) noexcept {
    draw_cloud_puff_impl(
        c, fb, p.cx, p.cy, p.rx, p.ry, p.alpha,
        p.top.r, p.top.g, p.top.b, p.bot.r, p.bot.g, p.bot.b
    );
}

} // namespace detail

// Layer 1: biome-blended sky gradient, horizon glow, 4 Amiga copperbars,
// and 4x4 Bayer ordered dithering.
inline void draw_sky(const FrameCtx& c, Framebuffer& fb) noexcept {
    const float sy = c.sky_scale;
    const detail::CopperBar bars[4] = {
        {(34.0f + fast_sin(c.t * 0.95f) * 20.0f) * sy, {10, 75, 220}},
        {(46.0f + fast_sin(c.t * 0.95f + 0.9f) * 22.0f) * sy, {0, 175, 255}},
        {(58.0f + fast_sin(c.t * 0.95f + 1.8f) * 20.0f) * sy, {90, 235, 255}},
        {(70.0f + fast_sin(c.t * 0.65f + 2.7f) * 16.0f) * sy, {35, 95, 200}},
    };
    const float half_h = 10.5f * sy;

    const float copper_strength = lerp_f(1.0f, c.scene_mix(0.34f, 0.12f, 0.08f), c.world_vis);
    const ColorF hg_col = lerp_color(
        {42.0f, 175.0f, 215.0f},
        c.scene_mix_color({54.0f, 175.0f, 195.0f}, {165.0f, 88.0f, 76.0f}, {48.0f, 165.0f, 210.0f}),
        c.world_vis
    );
    const int hg_band = max_i(static_cast<int>(18.0f * sy), 18);

    for (int y = 0; y <= c.horizon; ++y) {
        const float ny = static_cast<float>(y) / static_cast<float>(c.horizon);
        const float ny2 = ny * ny;

        const ColorF sky{
            c.scene_mix(4.0f + ny2 * 26.0f, 14.0f + ny2 * 96.0f, 2.0f + ny2 * 14.0f),
            c.scene_mix(14.0f + ny2 * 88.0f, 12.0f + ny2 * 48.0f, 10.0f + ny2 * 52.0f),
            c.scene_mix(34.0f + ny * 108.0f, 46.0f + ny * 68.0f, 28.0f + ny * 86.0f),
        };

        Rgb s = lerp_color({2.0f + ny2 * 10.0f, 8.0f + ny2 * 52.0f, 24.0f + ny * 96.0f},
                           sky, c.world_vis).to_rgb();

        const int dist_h = c.horizon - y;
        if (dist_h < hg_band) {
            float hg = 1.0f - static_cast<float>(dist_h) / static_cast<float>(hg_band);
            hg = hg * hg * hg;
            s += (hg_col * hg).to_rgb();
        }

        if (copper_strength > 0.02f) {
            for (const auto& bar : bars) {
                const float dy = abs_f(static_cast<float>(y) - bar.y);
                if (dy < half_h) {
                    const float k = 1.0f - (dy / half_h);
                    const float body = k * k * copper_strength;
                    const float spec = body * k * k;
                    s.r += static_cast<int>(static_cast<float>(bar.color.r) * body + 95.0f * spec);
                    s.g += static_cast<int>(static_cast<float>(bar.color.g) * body + 120.0f * spec);
                    s.b += static_cast<int>(static_cast<float>(bar.color.b) * body + 130.0f * spec);
                }
            }
        }

        const int scan = scan_factor(y);
        const auto& brow = BAYER[y & 3];
        const std::uint32_t tile[4] = {
            Abgr::from_scanned_rgb(s + static_cast<int>(brow[0]), scan).value,
            Abgr::from_scanned_rgb(s + static_cast<int>(brow[1]), scan).value,
            Abgr::from_scanned_rgb(s + static_cast<int>(brow[2]), scan).value,
            Abgr::from_scanned_rgb(s + static_cast<int>(brow[3]), scan).value,
        };

        auto row = fb.row(y);
        for (int x = 0; x < c.w; ++x) {
            row[static_cast<std::size_t>(x)] = tile[x & 3];
        }
    }
}

// Layer 2: 3D perspective starfield with boost-reactive streaks + shooting stars.
inline void draw_stars(const FrameCtx& c, Framebuffer& fb) noexcept {
    const float star_vis = lerp_f(1.0f, c.scene_mix(0.55f, 0.18f, 0.85f), c.world_vis);
    const float cx = static_cast<float>(c.w / 2);
    const float cy = static_cast<float>(c.horizon) - 16.0f * c.sky_scale;
    const float sx_k = 95.0f * c.w_scale;
    const float sy_k = 65.0f * c.sky_scale;
    const float boost = max_f(c.throttle, 0.0f);
    const float streak_step = 0.016f * (1.0f + boost * 0.85f);
    const int streak_n = (boost > 0.25f) ? 4 : 3;

    for (int i = 0; i < NUM_STARS; ++i) {
        const std::uint32_t id = static_cast<std::uint32_t>(i + 1) * 3u;
        const float sx0 = (hash_f(id) - 0.5f) * 2.4f;
        const float sy0 = (hash_f(id + 1u) - 0.5f) * 1.4f;
        const float z0 = hash_f(id + 2u);

        const float speed = 0.20f + static_cast<float>(i & 3) * 0.05f;
        float pz = z0 - c.journey_t * speed;
        pz -= static_cast<float>(floor_i(pz));
        pz += 0.03f;

        float bright = 1.03f - pz;
        bright = bright * bright * star_vis;

        for (int s = 0; s < streak_n; ++s) {
            const float tz = pz + static_cast<float>(s) * streak_step;
            const int px = static_cast<int>(cx + (sx0 / tz) * sx_k);
            const int py = static_cast<int>(cy + (sy0 / tz) * sy_k);
            if (py >= c.horizon) {
                continue;
            }

            float fade = 0.12f * boost;
            if (s == 0) fade = 1.0f;
            else if (s == 1) fade = 0.48f;
            else if (s == 2) fade = 0.22f;

            fb.blend_add(
                px,
                py,
                static_cast<int>(150.0f * bright * fade),
                static_cast<int>(215.0f * bright * fade),
                static_cast<int>(245.0f * bright * fade)
            );
        }
    }

    detail::draw_shooting_stars(
        c, fb, (c.weights.valley * 0.75f + c.weights.alpine) * c.world_vis
    );
}

// Layer 3: undulating dual-curtain aurora borealis active in the Alpine biome.
inline void draw_aurora(const FrameCtx& c, Framebuffer& fb) noexcept {
    if (c.weights.alpine <= 0.01f) {
        return;
    }

    const float sy = c.sky_scale;
    const float band1_lo = 14.0f * sy;
    const float band1_hi = 26.0f * sy;
    const float band2_lo = 10.0f * sy;
    const float band2_hi = 22.0f * sy;
    const float inv_b1_lo = 1.0f / band1_lo;
    const float inv_b1_hi = 1.0f / band1_hi;
    const float inv_b2_lo = 1.0f / band2_lo;
    const float inv_b2_hi = 1.0f / band2_hi;
    const float alp_b2 = 55.0f * c.weights.alpine;
    const int y_limit = c.horizon - 12;
    if (y_limit <= 6) {
        return;
    }

    for (int x = 0; x < c.w; ++x) {
        const float fx = static_cast<float>(x) * 0.025f;
        const float wave1 =
            (fast_sin(fx * 1.4f + c.t * 0.38f) * 14.0f
             + fast_sin(fx * 3.1f - c.t * 0.24f) * 6.0f) * sy;
        const float wave2 = fast_sin(fx * 1.9f - c.t * 0.31f + 2.0f) * 11.0f * sy;

        const float base_y1 = 30.0f * sy + wave1;
        const float base_y2 = 46.0f * sy + wave2;
        const float shimmer_alp =
            (0.65f + 0.35f * fast_sin(fx * 4.5f + c.t * 0.7f)) * c.weights.alpine;

        const int y_min = max_i(floor_i(min_f(base_y1 - band1_lo, base_y2 - band2_lo)), 6);
        const int y_max = min_i(floor_i(max_f(base_y1 + band1_hi, base_y2 + band2_hi)) + 1, y_limit);
        if (y_min >= y_max) {
            continue;
        }

        // Direct 2D [y, x] access: no closure wrapper, no redundant bounds check.
        for (int y = y_min; y < y_max; ++y) {
            const float d1 = static_cast<float>(y) - base_y1;
            const float d2 = static_cast<float>(y) - base_y2;

            const float a1 = (d1 > -band1_lo && d1 < band1_hi)
                ? (1.0f - (d1 < 0.0f ? (-d1 * inv_b1_lo) : (d1 * inv_b1_hi)))
                : 0.0f;
            const float a2 = (d2 > -band2_lo && d2 < band2_hi)
                ? (1.0f - (d2 < 0.0f ? (-d2 * inv_b2_lo) : (d2 * inv_b2_hi)))
                : 0.0f;

            const float intensity = (a1 * a1 * 0.75f + a2 * a2 * 0.55f) * shimmer_alp;
            if (intensity <= 0.02f) {
                continue;
            }

            std::uint32_t& px = fb[y, x];
            px = Abgr{px}.blend_add(
                static_cast<int>(18.0f * intensity),
                static_cast<int>(155.0f * intensity),
                static_cast<int>(135.0f * intensity + a2 * alp_b2)
            ).value;
        }
    }
}

// Layer 4: sunset coast solar disk with horizon glare, 3-stop gradient,
// animated retro scan-slices, anti-aliased rim, and radial halo.
inline void draw_sunset_sun(const FrameCtx& c, Framebuffer& fb) noexcept {
    if (c.weights.coast <= 0.01f) {
        return;
    }

    const int sun_x = static_cast<int>(c.sun_x);
    const int rad = max_i(static_cast<int>(24.0f * lerp_f(0.82f, 1.0f, c.w_scale)), 10);
    const int sun_y = c.horizon - (rad * 10) / 24;

    const float r_f = static_cast<float>(rad);
    const float r2 = r_f * r_f;
    const float inv_2r = 1.0f / (2.0f * r_f);
    const int halo_rad = rad + 16;
    const float halo_span = static_cast<float>(halo_rad * halo_rad) - r2;

    // Wide low-sun atmospheric glare along the horizon.
    const int glare_w = rad * 3;
    const int glare_h = max_i(static_cast<int>(12.0f * c.sky_scale), 8);
    for (int gy = 0; gy < glare_h; ++gy) {
        const int y = c.horizon - gy;
        if (y < 0) {
            break;
        }
        float vy = 1.0f - static_cast<float>(gy) / static_cast<float>(glare_h);
        vy = vy * vy;
        for (int dx = -glare_w; dx <= glare_w; ++dx) {
            const int x = sun_x + dx;
            if (x < 0 || x >= c.w) {
                continue;
            }
            const float vx = 1.0f - static_cast<float>(abs_i(dx)) / static_cast<float>(glare_w);
            const float g = vx * vx * vy * 0.28f * c.weights.coast;
            if (g > 0.005f) {
                fb.blend_add(
                    x,
                    y,
                    static_cast<int>(210.0f * g),
                    static_cast<int>(85.0f * g),
                    static_cast<int>(65.0f * g)
                );
            }
        }
    }

    const int y_min = max_i(sun_y - halo_rad, 0);
    const int x_min = max_i(sun_x - halo_rad, 0);
    const int x_max = min_i(sun_x + halo_rad, c.w - 1);
    const int disk_r2 = (rad + 1) * (rad + 1);
    const int halo_r2 = halo_rad * halo_rad;

    for (int y = y_min; y <= c.horizon; ++y) {
        const int dy = y - sun_y;
        const int dy2 = dy * dy;

        const float ny = clamp_f(
            static_cast<float>(y - (sun_y - rad)) / static_cast<float>(rad * 2),
            0.0f,
            1.0f
        );
        const ColorF sun_col = (ny < 0.5f)
            ? ColorF{255.0f, lerp_f(246.0f, 162.0f, ny * 2.0f), lerp_f(188.0f, 68.0f, ny * 2.0f)}
            : ColorF{
                lerp_f(255.0f, 226.0f, (ny - 0.5f) * 2.0f),
                lerp_f(162.0f, 52.0f, (ny - 0.5f) * 2.0f),
                lerp_f(68.0f, 98.0f, (ny - 0.5f) * 2.0f),
              };

        float slice_alpha = 1.0f;
        if (ny > 0.48f) {
            const float low = (ny - 0.48f) / 0.52f;
            const float phase = wrap_f(low * 5.0f - c.t * 0.18f, 1.0f);
            const float gap = 0.08f + low * 0.22f;
            if (phase < gap) {
                const float edge_s =
                    smoothstep(0.0f, 0.04f, phase) * (1.0f - smoothstep(gap - 0.04f, gap, phase));
                slice_alpha = 1.0f - edge_s * (0.55f + low * 0.30f);
            }
        }

        const Rgb scol = sun_col.to_rgb();

        for (int x = x_min; x <= x_max; ++x) {
            const int dx = x - sun_x;
            const int d2 = dx * dx + dy2;

            if (d2 <= disk_r2) {
                const float aa = clamp_f((r2 - static_cast<float>(d2)) * inv_2r + 0.5f, 0.0f, 1.0f);
                if (aa > 0.0f) {
                    fb.blend_alpha(x, y, scol, 0.96f * aa * slice_alpha * c.weights.coast);
                }
                if (aa < 1.0f) {
                    const float rim = (1.0f - aa) * 0.45f * c.weights.coast;
                    fb.blend_add(
                        x,
                        y,
                        static_cast<int>(220.0f * rim),
                        static_cast<int>(115.0f * rim),
                        static_cast<int>(70.0f * rim)
                    );
                }
            } else if (d2 <= halo_r2) {
                const float h = 1.0f - (static_cast<float>(d2) - r2) / halo_span;
                const float h2 = h * h;
                const float halo = (h2 * h * 0.42f + h2 * 0.12f) * c.weights.coast;
                fb.blend_add(
                    x,
                    y,
                    static_cast<int>(225.0f * halo),
                    static_cast<int>(105.0f * halo),
                    static_cast<int>(68.0f * halo)
                );
            }
        }
    }
}

// Layer 5: stratified two-plane parallax clouds (3 overlapping puffs per bank).
inline void draw_clouds(const FrameCtx& c, Framebuffer& fb) noexcept {
    if (c.world_vis <= 0.01f) {
        return;
    }

    const Rgb top = c.scene_mix_color(
        {14.0f, 34.0f, 68.0f}, {58.0f, 34.0f, 74.0f}, {22.0f, 46.0f, 76.0f}
    ).to_rgb();
    const Rgb bot = c.scene_mix_color(
        {36.0f, 112.0f, 156.0f}, {215.0f, 118.0f, 110.0f}, {70.0f, 148.0f, 182.0f}
    ).to_rgb();

    const float density = c.world_vis * c.scene_mix(0.44f, 0.56f, 0.26f);
    const float wrap_w = static_cast<float>(c.w + 140);

    for (int i = 0; i < NUM_CLOUDS; ++i) {
        const std::uint32_t id = static_cast<std::uint32_t>(i + 31) * 11u;
        const bool near_layer = (i >= NUM_CLOUDS / 2);

        const float speed = near_layer ? 4.2f : 1.9f;
        const float parallax = near_layer ? 11.0f : 5.0f;
        const float start_x = hash_f(id) * wrap_w;
        const int base_y = static_cast<int>(
            (near_layer ? (44.0f + hash_f(id + 1u) * 28.0f) : (16.0f + hash_f(id + 1u) * 24.0f))
            * c.sky_scale
        );

        const float raw_x = start_x - c.t * speed - c.curve_drift * parallax;
        const int cx = static_cast<int>(wrap_f(raw_x, wrap_w)) - 70;

        const int rx = near_layer
            ? (20 + static_cast<int>(hash_f(id + 2u) * 14.0f))
            : (15 + static_cast<int>(hash_f(id + 2u) * 10.0f));
        const int ry = near_layer
            ? (5 + static_cast<int>(hash_f(id + 3u) * 3.0f))
            : (3 + static_cast<int>(hash_f(id + 3u) * 2.0f));
        const float a = density * (near_layer ? 1.0f : 0.72f);

        detail::draw_cloud_puff(c, fb, {
            .cx = cx - rx / 2, .cy = base_y + 1, .rx = (rx * 3) / 4, .ry = (ry * 4) / 5,
            .top = top, .bot = bot, .alpha = a * 0.85f,
        });
        detail::draw_cloud_puff(c, fb, {
            .cx = cx + rx / 2, .cy = base_y + 1, .rx = (rx * 2) / 3, .ry = (ry * 4) / 5,
            .top = top, .bot = bot, .alpha = a * 0.85f,
        });
        detail::draw_cloud_puff(c, fb, {
            .cx = cx, .cy = base_y - 1, .rx = rx, .ry = ry,
            .top = top, .bot = bot, .alpha = a,
        });
    }
}

} // namespace pw::layers
