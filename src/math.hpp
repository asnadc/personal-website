#pragma once

// Freestanding constexpr math primitives matching the C99/Rust bit-exact
// engine without <cmath> / libm.

#include "config.hpp"

namespace pw {

[[nodiscard]] constexpr bool is_nan_f(float x) noexcept {
    return (bit_cast<std::uint32_t>(x) & 0x7FFF'FFFFu) > 0x7F80'0000u;
}

[[nodiscard]] constexpr bool is_finite_f(float x) noexcept {
    return (bit_cast<std::uint32_t>(x) & 0x7F80'0000u) != 0x7F80'0000u;
}

[[nodiscard]] constexpr float abs_f(float x) noexcept {
    return bit_cast<float>(bit_cast<std::uint32_t>(x) & 0x7FFF'FFFFu);
}

[[nodiscard]] constexpr int abs_i(int x) noexcept {
    return x < 0 ? -x : x;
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

[[nodiscard]] constexpr int floor_i(float x) noexcept {
    const int i = static_cast<int>(x);
    return (x < static_cast<float>(i)) ? (i - 1) : i;
}

[[nodiscard]] constexpr int round_i(float x) noexcept {
    return floor_i(x + 0.5f);
}

[[nodiscard]] constexpr int clamp_i(int x, int lo, int hi) noexcept
    PW_PRE(lo <= hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

[[nodiscard]] constexpr float clamp_f(float x, float lo, float hi) noexcept
    PW_PRE(lo <= hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

[[nodiscard]] constexpr float lerp_f(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

[[nodiscard]] constexpr float wrap_f(float x, float period) noexcept
    PW_PRE(period > 0.0f) {
    return x - period * static_cast<float>(floor_i(x / period));
}

[[nodiscard]] constexpr float smoothstep(float edge0, float edge1, float x) noexcept
    PW_PRE(edge1 > edge0) {
    const float u = clamp_f((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

// Compile-time: IEEE-754 half-exponent initial guess + 4 Newton-Raphson steps.
// Runtime: native IEEE-754 f32.sqrt (1-byte opcode in WebAssembly Core 1.0 MVP),
// bit-identical to the compile-time Newton-Raphson path.
[[nodiscard]] constexpr float sqrt_f(float x) noexcept {
    if (x <= 0.0f || is_nan_f(x)) {
        return 0.0f;
    }
    if consteval {
        float g = bit_cast<float>((bit_cast<std::uint32_t>(x) >> 1u) + 0x1FC0'0000u);
        g = 0.5f * (g + x / g);
        g = 0.5f * (g + x / g);
        g = 0.5f * (g + x / g);
        return 0.5f * (g + x / g);
    } else {
        return __builtin_sqrtf(x);
    }
}

// Fast parabolic sine approximation with range reduction to [-pi, pi].
[[nodiscard]] constexpr float fast_sin(float x) noexcept {
    constexpr float INV_TWO_PI = 0.15915494f;
    const float half = (x >= 0.0f) ? 0.5f : -0.5f;
    x -= TAU * static_cast<float>(static_cast<int>(x * INV_TWO_PI + half));
    const float ax = abs_f(x);
    const float y = (1.2732395f * x) - (0.40528473f * x * ax);
    const float ay = abs_f(y);
    return 0.225f * (y * ay - y) + y;
}

[[nodiscard]] constexpr std::uint32_t hash_u32(std::uint32_t x) noexcept {
    x ^= x >> 16u;
    x *= 0x7FEB'352Du;
    x ^= x >> 15u;
    x *= 0x846C'A68Bu;
    x ^= x >> 16u;
    return x;
}

[[nodiscard]] constexpr float hash_f(std::uint32_t seed) noexcept {
    return static_cast<float>(hash_u32(seed) & 0xFFFFu) / 65535.0f;
}

[[nodiscard]] constexpr float depth_fog(float depth) noexcept {
    return 1.0f / (1.0f + depth * depth * 0.015f);
}

// Euclidean remainder for positive divisor (matches Rust rem_euclid).
[[nodiscard]] constexpr int rem_euclid(int a, int m) noexcept
    PW_PRE(m > 0) {
    const int r = a % m;
    return r < 0 ? (r + m) : r;
}

} // namespace pw
