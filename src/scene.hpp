#pragma once

#include "color.hpp"
#include "config.hpp"
#include "math.hpp"

namespace pw {

// Smooth periodic scene weights summing to 1.0: Valley -> Coast -> Alpine.
struct BiomeWeights {
    float valley = 1.0f;
    float coast = 0.0f;
    float alpine = 0.0f;

    [[nodiscard]] constexpr bool operator==(const BiomeWeights&) const noexcept = default;

    [[nodiscard]] static constexpr BiomeWeights at(float t) noexcept {
        if (t < 0.0f) t = 0.0f;
        const float ct = wrap_f(t, CYCLE_LEN);

        const float to_coast = smoothstep(11.0f, 15.0f, ct);
        const float to_alp = smoothstep(26.0f, 30.0f, ct);
        const float to_val = smoothstep(41.0f, 45.0f, ct);

        const float coast_w = to_coast * (1.0f - to_alp);
        const float alpine_w = to_alp * (1.0f - to_val);
        // Clamp away -1 ULP rounding noise (e.g. -2.98e-8) during coast -> alpine.
        const float valley_w = max_f(1.0f - coast_w - alpine_w, 0.0f);

        return {valley_w, coast_w, alpine_w};
    }

    [[nodiscard]] constexpr float mix(float val, float cst, float alp) const noexcept {
        return valley * val + coast * cst + alpine * alp;
    }

    [[nodiscard]] constexpr ColorF mix_color(ColorF val, ColorF cst, ColorF alp) const noexcept {
        return {
            mix(val.r, cst.r, alp.r),
            mix(val.g, cst.g, alp.g),
            mix(val.b, cst.b, alp.b),
        };
    }
};

// Immutable per-frame rendering context shared across all 11 layers.
struct FrameCtx {
    int w = BASE_W;
    int h = BASE_H;
    int horizon = BASE_HORIZON;
    float ground_h = BASE_GROUND_H;
    float w_scale = 1.0f;
    float sky_scale = 1.0f;
    float cam_scale = 1.0f;

    float t = 0.0f;
    float journey_t = 0.0f;
    float steer = 0.0f;
    float throttle = 0.0f;
    float ship_enter = 0.0f;
    float world_vis = 0.0f;
    float birds_vis = 0.0f;

    BiomeWeights weights{};
    float curve = 0.0f;
    float curve_drift = 0.0f;
    float sun_x = 0.0f;
    Rgb fog{};

    [[nodiscard]] static constexpr FrameCtx make(int w, int h, float t, float jt,
                                                 float steer_in, float throttle_in) noexcept
        PW_PRE(w > 0 && h > 0) {
        const int horizon = (h * BASE_HORIZON + BASE_H / 2) / BASE_H;
        const float ground_h = static_cast<float>(h - horizon);
        const float w_scale = static_cast<float>(w) / static_cast<float>(BASE_W);
        const float sky_scale = static_cast<float>(horizon) / static_cast<float>(BASE_HORIZON);
        const float cam_scale = (ground_h / BASE_GROUND_H) / w_scale;

        const float steer = clamp_f(steer_in, -1.0f, 1.0f);
        const float throttle = clamp_f(throttle_in, -1.0f, 1.0f);
        const float ship_enter = smoothstep(0.0f, 1.3f, t);
        const float world_vis = smoothstep(0.0f, 3.0f, t);
        const float birds_vis = smoothstep(2.5f, 5.5f, t);

        const BiomeWeights weights = BiomeWeights::at(jt);

        const float curve = world_vis * (fast_sin(jt * 0.24f) + fast_sin(jt * 0.11f + 1.1f) * 0.55f);
        const float curve_drift = world_vis * (fast_sin(jt * 0.11f) * 2.4f + steer * 0.45f);
        const float sun_x = static_cast<float>(w) * 0.7375f - curve_drift * 5.0f * w_scale;

        const Rgb fog{
            static_cast<int>(weights.mix(8.0f, 54.0f, 14.0f)),
            static_cast<int>(weights.mix(46.0f, 34.0f, 52.0f)),
            static_cast<int>(weights.mix(76.0f, 68.0f, 86.0f)),
        };

        return {
            .w = w,
            .h = h,
            .horizon = horizon,
            .ground_h = ground_h,
            .w_scale = w_scale,
            .sky_scale = sky_scale,
            .cam_scale = cam_scale,
            .t = t,
            .journey_t = jt,
            .steer = steer,
            .throttle = throttle,
            .ship_enter = ship_enter,
            .world_vis = world_vis,
            .birds_vis = birds_vis,
            .weights = weights,
            .curve = curve,
            .curve_drift = curve_drift,
            .sun_x = sun_x,
            .fog = fog,
        };
    }

    [[nodiscard]] constexpr float scene_mix(float val, float cst, float alp) const noexcept {
        return weights.mix(val, cst, alp);
    }

    [[nodiscard]] constexpr float road_center_x(float inv_y) const noexcept {
        return static_cast<float>(w / 2) + curve * inv_y * inv_y * (56.0f * w_scale);
    }
};

} // namespace pw
