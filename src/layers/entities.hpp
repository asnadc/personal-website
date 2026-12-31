#pragma once

// Dynamic entity layers (7, 10, 11): upper-sky bird flock with articulated
// wings, gentle drifting Alpine snow, and third-person flying hover-glider.

#include "../color.hpp"
#include "../config.hpp"
#include "../fb.hpp"
#include "../math.hpp"
#include "../scene.hpp"

namespace pw::layers {

namespace detail {

struct NearBird {
    float fx1{};
    float fx2{};
    float ax1{};
    float ax2{};
    float ph{};
};

inline constexpr NearBird NEAR_BIRDS[5] = {
    {0.17f, 0.31f, 28.0f, 14.0f, 0.4f},
    {0.21f, 0.27f, 34.0f, 12.0f, 2.1f},
    {0.14f, 0.35f, 30.0f, 16.0f, 4.3f},
    {0.24f, 0.19f, 36.0f, 11.0f, 1.2f},
    {0.19f, 0.29f, 32.0f, 15.0f, 5.1f},
};

inline constexpr float BIRD_FLAP[NUM_BIRDS] = {4.0f, 4.6f, 5.0f, 4.3f, 5.3f, 5.8f, 6.4f};
inline constexpr float BIRD_GLIDE[NUM_BIRDS] = {0.56f, 0.72f, 0.64f, 0.81f, 0.69f, 0.85f, 0.61f};

} // namespace detail

// Layer 7: organic splitting/merging bird flock with lighting-aware underside.
inline void draw_birds(const FrameCtx& c, Framebuffer& fb) noexcept {
    const float birds_vis = c.birds_vis * (1.0f - c.weights.alpine * 0.85f);
    if (birds_vis <= 0.01f) {
        return;
    }

    const ColorF base_body = c.scene_mix_color(
        {10.0f, 26.0f, 48.0f}, {26.0f, 14.0f, 34.0f}, {12.0f, 30.0f, 52.0f}
    );
    const ColorF base_rim = c.scene_mix_color(
        {74.0f, 202.0f, 244.0f}, {250.0f, 170.0f, 96.0f}, {96.0f, 234.0f, 216.0f}
    );

    const float wrap_main = static_cast<float>(c.w + 160);
    const float flock_x = wrap_f(48.0f + c.t * 14.0f - c.curve_drift * 10.0f, wrap_main) - 80.0f;
    const float flock_y = 32.0f * c.sky_scale + fast_sin(c.t * 0.28f) * 6.0f * c.sky_scale;

    const float wrap_far = static_cast<float>(c.w + 110);
    const float sun_inv_w2 = 1.0f / ((58.0f * c.w_scale) * (58.0f * c.w_scale) + 1.0f);

    for (int i = 0; i < NUM_BIRDS; ++i) {
        const float flap = detail::BIRD_FLAP[i];
        const float glide = detail::BIRD_GLIDE[i];
        const std::uint32_t id = static_cast<std::uint32_t>(i + 17) * 5u;
        const float phase = hash_f(id + 3u) * TAU;
        const bool near_bird = (i < 5);

        float bx = 0.0f;
        float by = 0.0f;
        int span = 0;
        float alpha = 0.0f;
        float effort = 0.0f;

        if (near_bird) {
            const auto& nb = detail::NEAR_BIRDS[i];
            const float t1 = c.t * nb.fx1 + nb.ph;
            const float t2 = c.t * nb.fx2 + nb.ph * 1.7f;
            const float rel_x = fast_sin(t1) * nb.ax1 + fast_sin(t2) * nb.ax2;
            const float rel_y = fast_sin(c.t * (0.31f + static_cast<float>(i) * 0.07f) + phase) * 9.5f
                + fast_sin(c.t * 0.68f + nb.ph) * 3.5f;

            bx = wrap_f(flock_x + rel_x + 80.0f, wrap_main) - 80.0f;
            by = flock_y + rel_y * c.sky_scale;
            span = (i == 0) ? 5 : ((i <= 2) ? 4 : 3);
            const float base_a = (i == 0) ? 0.90f : ((span >= 4) ? 0.82f : 0.72f);
            alpha = base_a * birds_vis;
            effort = fast_sin(t1 + FRAC_PI_2) * 0.65f;
        } else {
            const int fi = i - 5;
            const float speed = (fi == 0) ? -5.8f : 7.4f;
            const float start_x = hash_f(id + 1u) * wrap_far;
            const float base_y = (14.0f + hash_f(id + 2u) * 20.0f) * c.sky_scale;
            bx = wrap_f(start_x + c.t * speed - c.curve_drift * 4.0f, wrap_far) - 55.0f;
            by = base_y + fast_sin(c.t * 0.55f + phase) * 3.0f * c.sky_scale;
            span = (fi == 0) ? 2 : 3;
            alpha = ((fi == 0) ? 0.48f : 0.58f) * birds_vis;
        }

        const float glide_env = fast_sin(c.t * glide + phase * 1.3f) + effort * 0.45f;
        const float flap_amp = 0.22f + 0.78f * smoothstep(-0.15f, 0.45f, glide_env);

        const float beat_in = fast_sin(c.t * flap + phase) * flap_amp;
        const float beat_out = fast_sin(c.t * flap + phase - 0.65f) * flap_amp;

        const int cx = round_i(bx);
        const int cy = round_i(by - beat_in * (near_bird ? 0.65f : 0.35f));
        if (cx < -8 || cx >= c.w + 8 || cy < 2 || cy >= c.horizon - 3) {
            continue;
        }

        const float horiz_k = clamp_f(static_cast<float>(cy) / static_cast<float>(c.horizon), 0.0f, 1.0f);
        float sun_prox = 0.0f;
        if (c.weights.coast > 0.01f) {
            const float sdx = bx - c.sun_x;
            sun_prox = (1.0f / (1.0f + sdx * sdx * sun_inv_w2)) * c.weights.coast;
        }

        const Rgb body = (base_body * (1.0f - sun_prox * 0.32f)).to_rgb();
        const Rgb rim = lerp_color(base_rim, {255.0f, 224.0f, 148.0f}, sun_prox * 0.75f).to_rgb();

        const float wing_open = 0.74f + 0.26f * clamp_f(0.5f - 0.5f * beat_in, 0.0f, 1.0f);
        const float light_k = min_f((0.48f + 0.52f * horiz_k + sun_prox * 0.42f) * wing_open, 1.25f);

        fb.blend_alpha(cx, cy, body, alpha);
        if (span >= 4) {
            fb.blend_alpha(cx + 1, cy, body, alpha);
            const float belly_a = 0.28f * light_k * alpha;
            fb.blend_alpha(cx, cy + 1, rim, belly_a);
            fb.blend_alpha(cx + 1, cy + 1, rim, belly_a * 0.85f);
        } else if (near_bird || sun_prox > 0.35f) {
            fb.blend_alpha(cx, cy + 1, rim, 0.22f * light_k * alpha);
        }

        int prev_wy = 0;
        for (int w = 1; w <= span; ++w) {
            const float wf = static_cast<float>(w) / static_cast<float>(span);
            const float arch = -1.35f * (4.0f * wf * (1.0f - wf)) + 0.30f * wf * wf;
            const float inner_k = wf * (1.0f - 0.40f * wf);
            const float outer_k = wf * wf;
            const float wy_f = arch
                + (beat_in * inner_k * 0.55f + beat_out * outer_k * 0.75f)
                    * static_cast<float>(span) * 0.52f;
            const int wy = round_i(wy_f);
            if (cy + wy >= c.horizon - 2) {
                continue;
            }

            const int lx = cx - w;
            const int rx = (span >= 4) ? (cx + 1 + w) : (cx + w);

            if (abs_i(wy - prev_wy) > 1) {
                const int mid_y = cy + (prev_wy + wy) / 2;
                fb.blend_alpha(lx, mid_y, body, alpha * 0.62f);
                fb.blend_alpha(rx, mid_y, body, alpha * 0.62f);
            }
            prev_wy = wy;

            const float tip_a = (w == span) ? (alpha * 0.85f) : alpha;
            fb.blend_alpha(lx, cy + wy, body, tip_a);
            fb.blend_alpha(rx, cy + wy, body, tip_a);

            if (w <= 2 && (span >= 4 || (w == 1 && (near_bird || sun_prox > 0.25f)))) {
                const float ra = (w == 1 ? 0.38f : 0.24f) * light_k * alpha;
                fb.blend_alpha(lx, cy + wy + 1, rim, ra);
                fb.blend_alpha(rx, cy + wy + 1, rim, ra);
            }
        }
    }
}

// Layer 10: gentle drifting snow particles active in the Aurora Alpine scene.
inline void draw_snow(const FrameCtx& c, Framebuffer& fb) noexcept {
    if (c.weights.alpine <= 0.01f) {
        return;
    }

    for (int i = 0; i < NUM_SNOW; ++i) {
        const std::uint32_t id = static_cast<std::uint32_t>(i + 53) * 7u;
        const float x0 = hash_f(id) * static_cast<float>(c.w);
        const float y0 = hash_f(id + 1u) * static_cast<float>(c.h);
        const float spd = 18.0f + hash_f(id + 2u) * 26.0f;
        const float drift = fast_sin(c.t * 1.2f + hash_f(id + 3u) * TAU) * 14.0f;

        const int sx = static_cast<int>(wrap_f(x0 + drift - c.journey_t * 12.0f, static_cast<float>(c.w)));
        const int sy = static_cast<int>(wrap_f(y0 + c.t * spd, static_cast<float>(c.h)));

        const float a = (0.40f + 0.35f * hash_f(id + 4u)) * c.weights.alpine;
        fb.blend_alpha(sx, sy, 210, 240, 255, a);
    }
}

// Layer 11: retro-futuristic flying hover-glider (rear 3rd-person view).
inline void draw_vehicle(const FrameCtx& c, Framebuffer& fb) noexcept {
    const float enter = c.ship_enter;
    if (enter <= 0.001f) {
        return;
    }

    const float thr = c.throttle;
    const float boost = max_f(thr, 0.0f);
    const float brake = max_f(-thr, 0.0f);

    const float bob = fast_sin(c.t * 2.5f) * (2.2f - boost * 0.45f);
    const float steer_scale = lerp_f(0.75f, 1.0f, c.w_scale);
    const float raw_dx = (c.curve * 15.0f + fast_sin(c.t * 0.85f) * 5.0f) * c.w_scale
        + c.steer * 24.0f * steer_scale;
    const float max_dx = max_f(static_cast<float>(c.w / 2) - 22.0f, 8.0f);

    const float ship_target_y =
        static_cast<float>(c.horizon) + c.ground_h * (44.0f / BASE_GROUND_H) - thr * 4.5f;
    const float cx_f = static_cast<float>(c.w / 2) + clamp_f(raw_dx, -max_dx, max_dx);
    const float cy_f = lerp_f(static_cast<float>(c.h + 24), ship_target_y, enter) + bob;

    const int cx = round_i(cx_f);
    const int cy = round_i(cy_f);
    const float bank = c.curve * 0.24f + c.steer * 0.16f;

    // Soft ground shadow underneath the craft.
    const int shadow_y = round_i(lerp_f(static_cast<float>(c.h + 28), ship_target_y + 19.0f, enter));
    const int shadow_w = static_cast<int>(17.0f - bob * 0.5f - thr * 1.5f);
    for (int dy = -2; dy <= 2; ++dy) {
        const int row_w = shadow_w - abs_i(dy) * 4;
        for (int dx = -row_w; dx <= row_w; ++dx) {
            fb.blend_alpha(cx + dx, shadow_y + dy, 0, 4, 14, 0.36f * enter);
        }
    }

    // Soft aerodynamic wingtip contrails curving with flight path and speed.
    const int trail_len = 15 + static_cast<int>(boost * 7.0f - brake * 5.0f);
    const float trail_base = (0.34f + boost * 0.16f - brake * 0.14f) * enter;
    const float trail_step_y = 0.85f + boost * 0.15f;
    for (int side = -1; side <= 1; side += 2) {
        const float tip_x = cx_f + static_cast<float>(side * 19);
        const float tip_y = cy_f + 4.5f + static_cast<float>(side * 19) * bank;

        for (int s = 1; s <= trail_len; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(trail_len);
            const float fade = (1.0f - u) * (1.0f - u) * trail_base;
            const int px = static_cast<int>(
                tip_x - (c.curve + c.steer * 0.6f) * u * u * 7.5f
                + static_cast<float>(side) * u * 2.5f
            );
            const int py = static_cast<int>(tip_y + static_cast<float>(s) * trail_step_y);
            fb.blend_alpha(px, py, 160, 232, 255, fade);
            if (s < trail_len / 2) {
                fb.blend_alpha(px - side, py, 120, 210, 250, fade * 0.55f);
            }
        }
    }

    // Swept delta wings with banking tilt and braking trim.
    for (int dx = -20; dx <= 20; ++dx) {
        const int adx = abs_i(dx);
        const int tilt_y = static_cast<int>(static_cast<float>(dx) * bank);
        const int wy_top = cy - 1 + (adx / 5) + tilt_y;
        const int wy_bot = cy + 3 + (adx / 8) + tilt_y;

        for (int y = wy_top; y <= wy_bot; ++y) {
            Rgb col{24, 52, 88};
            if (adx >= 17) {
                col = {40, 225, 255};
            } else if (y == wy_top) {
                col = {120, 215, 250};
            } else if (y == wy_bot) {
                if (brake > 0.05f && adx >= 6 && adx <= 15) {
                    col = {
                        12 + static_cast<int>(195.0f * brake),
                        26 + static_cast<int>(72.0f * brake),
                        52 + static_cast<int>(32.0f * brake),
                    };
                } else {
                    col = {12, 26, 52};
                }
            }
            fb.put_px(cx + dx, y, col);
        }
    }

    // Central fuselage body.
    for (int dy = -5; dy <= 4; ++dy) {
        const int hw = max_i((dy < 0) ? (6 + dy) : (7 - dy / 2), 2);
        for (int dx = -hw; dx <= hw; ++dx) {
            const int adx = abs_i(dx);
            const Rgb col = (adx <= 1 && dy <= 0)
                ? Rgb{170, 235, 255}
                : ((dy >= 3) ? Rgb{18, 34, 64} : Rgb{46, 88, 132});
            fb.put_px(cx + dx, cy + dy, col);
        }
    }

    // Glossy cockpit canopy.
    for (int dy = -4; dy <= -1; ++dy) {
        const int hw = (dy == -4) ? 2 : 3;
        for (int dx = -hw; dx <= hw; ++dx) {
            const Rgb col = (dx == -1 && dy <= -2) ? Rgb{110, 230, 255} : Rgb{10, 32, 66};
            fb.put_px(cx + dx, cy + dy, col);
        }
    }

    // Twin rear ion thrusters with boost afterburner plumes and brake dimming.
    const float pulse = (0.88f + 0.12f * fast_sin(c.t * 7.5f))
        * (1.0f + abs_f(c.steer) * 0.12f)
        * (1.0f + boost * 0.55f - brake * 0.45f);
    const int plume_len = (boost > 0.02f) ? (3 + static_cast<int>(boost * 11.0f)) : 0;
    const int glow_y1 = 3 + static_cast<int>(boost * 3.0f);

    for (int side = -1; side <= 1; side += 2) {
        const int tx = cx + side * 4;
        const int ty = cy + 3 + static_cast<int>(static_cast<float>(side * 4) * bank);

        fb.put_px(
            tx,
            ty,
            static_cast<int>(lerp_f(200.0f, 255.0f, boost)) - static_cast<int>(65.0f * brake),
            static_cast<int>(lerp_f(248.0f, 255.0f, boost)) - static_cast<int>(45.0f * brake),
            255 - static_cast<int>(30.0f * brake)
        );
        fb.put_px(
            tx + side,
            ty,
            90 + static_cast<int>(95.0f * boost) - static_cast<int>(35.0f * brake),
            220 + static_cast<int>(35.0f * boost) - static_cast<int>(40.0f * brake),
            255 - static_cast<int>(25.0f * brake)
        );

        if (plume_len > 0) {
            const float sway_k = (c.curve + c.steer * 0.6f) * 3.2f;
            for (int py_off = 1; py_off <= plume_len; ++py_off) {
                const float u = static_cast<float>(py_off) / static_cast<float>(plume_len + 1);
                const float k = (1.0f - u) * (1.0f - u) * boost * enter
                    * (0.90f + 0.10f * fast_sin(c.t * 12.0f + static_cast<float>(py_off + side)));
                const int px = tx - static_cast<int>(sway_k * u * u);
                const int py = ty + py_off;

                fb.blend_add(
                    px,
                    py,
                    static_cast<int>(165.0f * k),
                    static_cast<int>(235.0f * k),
                    static_cast<int>(255.0f * k)
                );
                if (u < 0.65f) {
                    const float edge_k = k * 0.55f;
                    const Rgb edge_c{
                        static_cast<int>(45.0f * edge_k),
                        static_cast<int>(175.0f * edge_k),
                        static_cast<int>(245.0f * edge_k),
                    };
                    fb.blend_add(px - 1, py, edge_c);
                    fb.blend_add(px + 1, py, edge_c);
                }
            }
        }

        for (int gy = -2; gy <= glow_y1; ++gy) {
            for (int gx = -2; gx <= 2; ++gx) {
                const float d2 = static_cast<float>(gx * gx + gy * gy);
                const float glow = (1.0f / (1.0f + d2 * 0.75f)) * pulse * enter;
                fb.blend_add(
                    tx + gx,
                    ty + gy,
                    static_cast<int>((35.0f + 55.0f * boost) * glow),
                    static_cast<int>((145.0f + 45.0f * boost) * glow),
                    static_cast<int>(205.0f * glow)
                );
            }
        }
    }
}

} // namespace pw::layers
