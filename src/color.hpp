#pragma once

// Little-endian ABGR pixel packing (Canvas ImageData), single-source 4x4 Bayer
// dithering table, CRT scanline attenuation, and strongly-typed RGB values.

#include "config.hpp"
#include "math.hpp"

namespace pw {

// Single authoritative 4x4 Bayer matrix (no manual match duplication).
inline constexpr std::int8_t BAYER[4][4] = {
    {-8,  0, -6,  2},
    { 4, -4,  6, -2},
    {-5,  3, -7,  1},
    { 7, -1,  5, -3},
};

[[nodiscard]] constexpr std::uint8_t clamp255(int v) noexcept {
    if (v < 0) {
        return 0u;
    }
    if (v > 255) {
        return 255u;
    }
    return static_cast<std::uint8_t>(v);
}

// Scale channel by scanline factor (7 on odd rows, 8 on even rows) without
// right-shifting negative values.
[[nodiscard]] constexpr int apply_scan(int v, int scan) noexcept
    PW_PRE(scan == 7 || scan == 8) {
    return v <= 0 ? 0 : ((v * scan) >> 3);
}

// Scanline multiplier for row y: 7/8 (~87.5%) on odd lines, 8/8 on even.
[[nodiscard]] constexpr int scan_factor(int y) noexcept {
    return (y & 1) != 0 ? 7 : 8;
}

struct Rgb;
struct ColorF;

// Compact 3-byte RGB triple for .rodata palettes.
struct Rgb8 {
    std::uint8_t r{};
    std::uint8_t g{};
    std::uint8_t b{};

    [[nodiscard]] constexpr ColorF to_f() const noexcept;
    [[nodiscard]] constexpr Rgb to_rgb() const noexcept;
    [[nodiscard]] constexpr bool operator==(const Rgb8&) const noexcept = default;
};
static_assert(sizeof(Rgb8) == 3, "Rgb8 must remain 3 bytes for compact .rodata");

// Signed integer RGB triple for shading & scanline composition.
struct Rgb {
    int r{};
    int g{};
    int b{};

    [[nodiscard]] constexpr ColorF to_f() const noexcept;

    [[nodiscard]] constexpr Rgb operator+(int d) const noexcept {
        return {r + d, g + d, b + d};
    }
    [[nodiscard]] constexpr Rgb operator+(Rgb o) const noexcept {
        return {r + o.r, g + o.g, b + o.b};
    }
    constexpr Rgb& operator+=(Rgb o) noexcept {
        r += o.r;
        g += o.g;
        b += o.b;
        return *this;
    }
    [[nodiscard]] constexpr bool operator==(const Rgb&) const noexcept = default;
};

// Floating-point RGB triple for linear fog & biome blending (bit-exact per channel).
struct ColorF {
    float r{};
    float g{};
    float b{};

    [[nodiscard]] constexpr Rgb to_rgb() const noexcept {
        return {static_cast<int>(r), static_cast<int>(g), static_cast<int>(b)};
    }

    [[nodiscard]] constexpr ColorF operator*(float s) const noexcept {
        return {r * s, g * s, b * s};
    }
    [[nodiscard]] constexpr ColorF operator+(ColorF o) const noexcept {
        return {r + o.r, g + o.g, b + o.b};
    }
    constexpr ColorF& operator+=(ColorF o) noexcept {
        r += o.r;
        g += o.g;
        b += o.b;
        return *this;
    }
};

constexpr ColorF Rgb8::to_f() const noexcept {
    return {static_cast<float>(r), static_cast<float>(g), static_cast<float>(b)};
}

constexpr Rgb Rgb8::to_rgb() const noexcept {
    return {static_cast<int>(r), static_cast<int>(g), static_cast<int>(b)};
}

constexpr ColorF Rgb::to_f() const noexcept {
    return {static_cast<float>(r), static_cast<float>(g), static_cast<float>(b)};
}

[[nodiscard]] constexpr ColorF lerp_color(ColorF a, ColorF b, float t) noexcept {
    return {lerp_f(a.r, b.r, t), lerp_f(a.g, b.g, t), lerp_f(a.b, b.b, t)};
}

// Packed 32-bit little-endian ABGR pixel (0xFFBBGGRR).
struct Abgr {
    std::uint32_t value{};

    [[nodiscard]] static constexpr Abgr from_rgb(int r, int g, int b) noexcept {
        const std::uint32_t px = 0xFF00'0000u
            | (static_cast<std::uint32_t>(clamp255(b)) << 16u)
            | (static_cast<std::uint32_t>(clamp255(g)) << 8u)
            | static_cast<std::uint32_t>(clamp255(r));
        return Abgr{px};
    }

    [[nodiscard]] PW_ATTR_ALWAYS_INLINE static constexpr Abgr from_rgb(Rgb c) noexcept {
        return from_rgb(c.r, c.g, c.b);
    }

    [[nodiscard]] static constexpr Abgr from_scanned_rgb(int r, int g, int b, int scan) noexcept {
        return from_rgb(apply_scan(r, scan), apply_scan(g, scan), apply_scan(b, scan));
    }

    [[nodiscard]] PW_ATTR_ALWAYS_INLINE static constexpr Abgr from_scanned_rgb(Rgb c, int scan) noexcept {
        return from_scanned_rgb(c.r, c.g, c.b, scan);
    }

    [[nodiscard]] constexpr Abgr blend_add(int ar, int ag, int ab) const noexcept {
        const int r = static_cast<int>(value & 0xFFu) + ar;
        const int g = static_cast<int>((value >> 8u) & 0xFFu) + ag;
        const int b = static_cast<int>((value >> 16u) & 0xFFu) + ab;
        return from_rgb(r, g, b);
    }

    [[nodiscard]] PW_ATTR_ALWAYS_INLINE constexpr Abgr blend_add(Rgb add) const noexcept {
        return blend_add(add.r, add.g, add.b);
    }

    [[nodiscard]] constexpr Abgr blend_alpha(int sr, int sg, int sb, float a) const noexcept {
        if (a > 1.0f) {
            a = 1.0f;
        }
        const int dr = static_cast<int>(value & 0xFFu);
        const int dg = static_cast<int>((value >> 8u) & 0xFFu);
        const int db = static_cast<int>((value >> 16u) & 0xFFu);
        const int r = static_cast<int>(static_cast<float>(dr) + static_cast<float>(sr - dr) * a);
        const int g = static_cast<int>(static_cast<float>(dg) + static_cast<float>(sg - dg) * a);
        const int b = static_cast<int>(static_cast<float>(db) + static_cast<float>(sb - db) * a);
        return from_rgb(r, g, b);
    }

    [[nodiscard]] PW_ATTR_ALWAYS_INLINE constexpr Abgr blend_alpha(Rgb src, float a) const noexcept {
        return blend_alpha(src.r, src.g, src.b, a);
    }

    [[nodiscard]] constexpr bool operator==(const Abgr&) const noexcept = default;
};

static_assert(sizeof(Abgr) == sizeof(std::uint32_t), "Abgr must be a 32-bit value type");

} // namespace pw
