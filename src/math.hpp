#pragma once

#include "config.hpp"

namespace pw {

[[nodiscard]] constexpr bool is_nan_f(float x) noexcept {
    const uint32_t bits = bit_cast<uint32_t>(x);
    return (bits & 0x7FFF'FFFFu) > 0x7F80'0000u;
}

[[nodiscard]] constexpr bool is_finite_f(float x) noexcept {
    const uint32_t bits = bit_cast<uint32_t>(x);
    return (bits & 0x7F80'0000u) != 0x7F80'0000u;
}

[[nodiscard]] constexpr float abs_f(float x) noexcept {
    return bit_cast<float>(bit_cast<uint32_t>(x) & 0x7FFF'FFFFu);
}

[[nodiscard]] constexpr int min_i(int a, int b) noexcept {
    return a < b ? a : b;
}

[[nodiscard]] constexpr int max_i(int a, int b) noexcept {
    return a > b ? a : b;
}

[[nodiscard]] constexpr float min_f(float a, float b) noexcept {
    return a < b ? a : b;
}

[[nodiscard]] constexpr float max_f(float a, float b) noexcept {
    return a > b ? a : b;
}

[[nodiscard]] constexpr uint32_t abs_diff_i(int a, int b) noexcept {
    const int64_t diff = static_cast<int64_t>(a) - static_cast<int64_t>(b);
    return static_cast<uint32_t>(diff < 0 ? -diff : diff);
}

[[nodiscard]] constexpr int floor_i(float x) noexcept {
    const int i = static_cast<int>(x);
    return x < static_cast<float>(i) ? (i - 1) : i;
}

[[nodiscard]] constexpr int round_i(float x) noexcept {
    return floor_i(x + 0.5f);
}

[[nodiscard]] constexpr int clamp_i(int x, int lo, int hi) noexcept PW_PRE(lo <= hi) {
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

[[nodiscard]] constexpr float clamp_f(float x, float lo, float hi) noexcept PW_PRE(lo <= hi) {
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

[[nodiscard]] constexpr float lerp_f(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

[[nodiscard]] constexpr float wrap_f(float x, float period) noexcept PW_PRE(period > 0.0f) {
    return x - period * static_cast<float>(floor_i(x / period));
}

[[nodiscard]] constexpr float smoothstep(float edge0, float edge1, float x) noexcept
    PW_PRE(edge1 > edge0) {
    const float u = clamp_f((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

// IEEE-754 half-exponent initial guess + 4 Newton-Raphson iterations.
// Converges bit-for-bit identically to the v1.0.0/v2.0.0 oracle without libm.
[[nodiscard]] constexpr float sqrt_f(float x) noexcept {
    if (x <= 0.0f || is_nan_f(x)) {
        return 0.0f;
    }
    float g = bit_cast<float>((bit_cast<uint32_t>(x) >> 1) + 0x1fc0'0000u);
    g = 0.5f * (g + x / g);
    g = 0.5f * (g + x / g);
    g = 0.5f * (g + x / g);
    return 0.5f * (g + x / g);
}

// Fast parabolic sine approximation with range reduction to [-pi, pi].
[[nodiscard]] constexpr float fast_sin(float x) noexcept {
    constexpr float TWO_PI = 6.28318530717958647692f;
    constexpr float INV_TWO_PI = 0.15915494f;
    const float half = x >= 0.0f ? 0.5f : -0.5f;
    x -= TWO_PI * static_cast<float>(static_cast<int>(x * INV_TWO_PI + half));
    const float ax = abs_f(x);
    const float y = (1.2732395f * x) - (0.40528473f * x * ax);
    const float ay = abs_f(y);
    return 0.225f * (y * ay - y) + y;
}

[[nodiscard]] constexpr uint32_t hash_u32(uint32_t x) noexcept {
    x ^= x >> 16;
    x *= 0x7feb'352du;
    x ^= x >> 15;
    x *= 0x846c'a68bu;
    x ^= x >> 16;
    return x;
}

[[nodiscard]] constexpr float hash_f(uint32_t seed) noexcept {
    return static_cast<float>(hash_u32(seed) & 0xFFFFu) / 65535.0f;
}

[[nodiscard]] constexpr float depth_fog(float depth) noexcept {
    return 1.0f / (1.0f + depth * depth * 0.015f);
}

} // namespace pw
