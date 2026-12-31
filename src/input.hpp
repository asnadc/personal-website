#pragma once

// Persistent simulation clock, frame pacing, pointer drag, and keyboard physics.
// Fixes the +/-INFINITY -> NaN poisoning bug present in both v1 (C99) and v2 (Rust)
// while remaining 100% bit-exact on every finite input sequence.

#include "config.hpp"
#include "math.hpp"

namespace pw {

inline constexpr float MIN_FRAME_DT = 0.014f;
inline constexpr float TIME_WRAP_THRESHOLD = 45'045.0f;
inline constexpr float TIME_WRAP_SPAN = 45'000.0f;

struct SimState {
    float elapsed = 0.0f;
    float journey_t = 0.0f;
    float frame_accum = 0.0f;
    float steer = 0.0f;
    float target_steer = 0.0f;
    float throttle = 0.0f;
    float target_throttle = 0.0f;
    float drag_start_x = 0.0f;
    float drag_start_y = 0.0f;
    float drag_start_steer = 0.0f;
    float drag_start_throttle = 0.0f;
    int drag_id = 0;
    bool has_rendered = false;
    bool key_left = false;
    bool key_right = false;
    bool key_up = false;
    bool key_down = false;
    bool drag_active = false;

    constexpr void mark_dirty() noexcept {
        has_rendered = false;
    }

    constexpr void on_ptr(int kind, int id, float x, float y, float vw, float vh) noexcept {
        if (kind == 0) {
            if (!drag_active && is_finite_f(x) && is_finite_f(y)) {
                drag_active = true;
                drag_id = id;
                drag_start_x = x;
                drag_start_y = y;
                drag_start_steer = steer;
                drag_start_throttle = throttle;
            }
        } else if (kind == 1) {
            if (drag_active && drag_id == id && is_finite_f(x) && is_finite_f(y)) {
                const float safe_vw = (is_finite_f(vw) && vw > 0.0f) ? vw : 320.0f;
                const float span_x = max_f(safe_vw * 0.45f, 120.0f);
                target_steer = clamp_f(
                    drag_start_steer + (x - drag_start_x) / span_x,
                    -1.0f,
                    1.0f
                );

                // Drag up accelerates (+1), drag down decelerates (-1), with +/-12 px deadzone.
                const float dy = drag_start_y - y;
                const float eff_dy = (dy > 12.0f)
                    ? (dy - 12.0f)
                    : ((dy < -12.0f) ? (dy + 12.0f) : 0.0f);
                const float safe_vh = (is_finite_f(vh) && vh > 0.0f) ? vh : 180.0f;
                const float span_y = max_f(safe_vh * 0.35f, 90.0f);
                target_throttle = clamp_f(
                    drag_start_throttle + eff_dy / span_y,
                    -1.0f,
                    1.0f
                );
            }
        } else if (drag_active && drag_id == id) {
            drag_active = false;
            if (!key_left && !key_right) {
                target_steer = 0.0f;
            }
            if (!key_up && !key_down) {
                target_throttle = 0.0f;
            }
        }
    }

    constexpr void on_key(int dir, int down) noexcept {
        switch (dir) {
        case -1: key_left = (down != 0); break;
        case  1: key_right = (down != 0); break;
        case  2: key_up = (down != 0); break;
        case -2: key_down = (down != 0); break;
        default:
            key_left = false;
            key_right = false;
            key_up = false;
            key_down = false;
            drag_active = false;
            target_steer = 0.0f;
            target_throttle = 0.0f;
            break;
        }
    }

    // Advance simulation clocks and smoothed controls.
    // Returns true when a new frame should be rendered (<= 60 Hz pacing).
    [[nodiscard]] constexpr bool advance(float dt) noexcept {
        if (dt <= 0.0f || is_nan_f(dt)) {
            dt = 0.0f;
        }
        dt = min_f(dt, 0.1f);

        frame_accum += dt;
        if (has_rendered && frame_accum < MIN_FRAME_DT) {
            return false;
        }
        const float step = min_f(frame_accum, 0.1f);
        frame_accum = 0.0f;
        has_rendered = true;

        elapsed += step;
        if (elapsed > TIME_WRAP_THRESHOLD) {
            elapsed -= TIME_WRAP_SPAN;
        }

        const int key_dir = static_cast<int>(key_right) - static_cast<int>(key_left);
        if (key_dir != 0) {
            target_steer = clamp_f(
                target_steer + static_cast<float>(key_dir) * step * 1.6f,
                -1.0f,
                1.0f
            );
        } else if (!drag_active) {
            target_steer = 0.0f;
        }

        const int thr_dir = static_cast<int>(key_up) - static_cast<int>(key_down);
        if (thr_dir != 0) {
            target_throttle = clamp_f(
                target_throttle + static_cast<float>(thr_dir) * step * 1.8f,
                -1.0f,
                1.0f
            );
        } else if (!drag_active) {
            target_throttle = 0.0f;
        }

        const float k = min_f(step * 4.5f, 1.0f);
        steer += (target_steer - steer) * k;
        if (target_steer == 0.0f && abs_f(steer) < 0.0005f) {
            steer = 0.0f;
        }

        const float tk_rate = (target_throttle == 0.0f) ? 2.8f : 4.5f;
        const float tk = min_f(step * tk_rate, 1.0f);
        throttle += (target_throttle - throttle) * tk;
        if (target_throttle == 0.0f && abs_f(throttle) < 0.0005f) {
            throttle = 0.0f;
        }

        const float speed_mult = (throttle >= 0.0f)
            ? (1.0f + throttle * 0.90f)
            : (1.0f + throttle * 0.55f);
        journey_t += step * speed_mult;
        if (journey_t > TIME_WRAP_THRESHOLD) {
            journey_t -= TIME_WRAP_SPAN;
        }

        return true;
    }
};

} // namespace pw
