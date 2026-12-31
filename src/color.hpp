#pragma once

#include "config.hpp"
#include "math.hpp"

namespace pw {

// Single source of truth for the 4x4 Amiga-style ordered dithering matrix.
inline constexpr int8_t BAYER[4][4] = {
    {-8,  0, -6,  2},
    { 4, -4,  6, -2},
    {-5,  3, -7,  1},
    { 7, -1,  5, -3},
};

[[nodiscard]] constexpr uint8_t clamp255(int v) noexcept {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return static_cast<uint8_t>(v);
}

// Scale channel by scanline factor (7 on odd rows, 8 on even rows)
// without shifting negative integers.
[[nodiscard]] constexpr int apply_scan(int v, int scan) noexcept {
    return v <= 0 ? 0 : ((v * scan) >> 3);
}

// Scanline multiplier for row y: 7/8 (~87.5%) on odd lines, 8/8 on even.
[[nodiscard]] constexpr int scan_factor(int y) noexcept {
    return (y & 1) != 0 ? 7 : 8;
}

// Compact 3-byte palette color for static .rodata tables.
struct Rgb8 {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
};
static_assert(sizeof(Rgb8) == 3);

// Integer RGB color passed by value (scalar-replaced by LLVM SROA).
struct Rgb {
    int r = 0;
    int g = 0;
    int b = 0;

    [[nodiscard]] constexpr bool operator==(const Rgb&) const noexcept = default;

    [[nodiscard]] static constexpr Rgb from_u8(Rgb8 c) noexcept {
        return {static_cast<int>(c.r), static_cast<int>(c.g), static_cast<int>(c.b)};
    }
};

// Floating-point RGB color for clean fog/biome interpolation without triplicating R/G/B logic.
struct ColorF {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;

    [[nodiscard]] static constexpr ColorF from_rgb(Rgb c) noexcept {
        return {static_cast<float>(c.r), static_cast<float>(c.g), static_cast<float>(c.b)};
    }

    [[nodiscard]] static constexpr ColorF from_u8(Rgb8 c) noexcept {
        return {static_cast<float>(c.r), static_cast<float>(c.g), static_cast<float>(c.b)};
    }

    [[nodiscard]] constexpr Rgb to_rgb() const noexcept {
        return {static_cast<int>(r), static_cast<int>(g), static_cast<int>(b)};
    }

    [[nodiscard]] static constexpr ColorF lerp(ColorF a, ColorF b, float t) noexcept {
        return {lerp_f(a.r, b.r, t), lerp_f(a.g, b.g, t), lerp_f(a.b, b.b, t)};
    }
};

// Packed 32-bit little-endian ABGR pixel (0xFFBBGGRR -> [R, G, B, 0xFF] for Canvas ImageData).
struct Abgr {
    uint32_t raw = 0;

    [[nodiscard]] constexpr bool operator==(const Abgr&) const noexcept = default;

    [[nodiscard]] static constexpr Abgr from_rgb(int r, int g, int b) noexcept {
        const uint32_t px = 0xFF00'0000u
            | (static_cast<uint32_t>(clamp255(b)) << 16)
            | (static_cast<uint32_t>(clamp255(g)) << 8)
            | static_cast<uint32_t>(clamp255(r));
        return {px};
    }

    [[nodiscard]] static constexpr Abgr from_rgb(Rgb c) noexcept {
        return from_rgb(c.r, c.g, c.b);
    }

    [[nodiscard]] static constexpr Abgr from_scanned_rgb(int r, int g, int b, int scan) noexcept {
        return from_rgb(apply_scan(r, scan), apply_scan(g, scan), apply_scan(b, scan));
    }

    [[nodiscard]] static constexpr Abgr from_scanned_rgb(Rgb c, int scan) noexcept {
        return from_scanned_rgb(c.r, c.g, c.b, scan);
    }

    [[nodiscard]] constexpr Abgr blend_add(int ar, int ag, int ab) const noexcept {
        const int r = static_cast<int>(raw & 0xFFu) + ar;
        const int g = static_cast<int>((raw >> 8) & 0xFFu) + ag;
        const int b = static_cast<int>((raw >> 16) & 0xFFu) + ab;
        return from_rgb(r, g, b);
    }

    [[nodiscard]] constexpr Abgr blend_alpha(int sr, int sg, int sb, float a) const noexcept {
        if (a > 1.0f) a = 1.0f;
        const int dr = static_cast<int>(raw & 0xFFu);
        const int dg = static_cast<int>((raw >> 8) & 0xFFu);
        const int db = static_cast<int>((raw >> 16) & 0xFFu);
        const int r = static_cast<int>(static_cast<float>(dr) + static_cast<float>(sr - dr) * a);
        const int g = static_cast<int>(static_cast<float>(dg) + static_cast<float>(sg - dg) * a);
        const int b = static_cast<int>(static_cast<float>(db) + static_cast<float>(sb - db) * a);
        return from_rgb(r, g, b);
    }
};
static_assert(sizeof(Abgr) == sizeof(uint32_t));

} // namespace pw
