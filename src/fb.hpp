#pragma once

// Adaptive static framebuffer with decoupled .bss pixel storage,
// C++23/26 multidimensional subscript operator[y, x], Contracts preconditions,
// and UB-free resize arithmetic.

#include "color.hpp"
#include "config.hpp"
#include "math.hpp"

namespace pw {

// Decoupled static backing store: lives 100% in .bss (0 bytes in .wasm).
// Non-copyable via C++26 deleted-with-reason to prevent accidental 256 KiB copies.
struct alignas(16) FramebufferStorage {
    std::uint32_t pixels[MAX_PIXELS]{};

    constexpr FramebufferStorage() noexcept = default;
    FramebufferStorage(const FramebufferStorage&)
        PW_DELETE_REASON("FramebufferStorage is 256 KiB; pass by reference or Framebuffer view");
    FramebufferStorage& operator=(const FramebufferStorage&)
        PW_DELETE_REASON("FramebufferStorage is 256 KiB; pass by reference or Framebuffer view");
};

struct ResizeResult {
    std::uint32_t packed_dims{};
    bool changed{};
};

class Framebuffer {
public:
    constexpr explicit Framebuffer(std::uint32_t* storage) noexcept
        PW_PRE(storage != nullptr)
        : pixels_(storage) {}

    Framebuffer(const Framebuffer&)
        PW_DELETE_REASON("Framebuffer is a mutable handle to backing storage; pass by reference");
    Framebuffer& operator=(const Framebuffer&)
        PW_DELETE_REASON("Framebuffer is a mutable handle to backing storage; pass by reference");

    [[nodiscard]] constexpr int width() const noexcept { return w_; }
    [[nodiscard]] constexpr int height() const noexcept { return h_; }

    [[nodiscard]] constexpr std::uint32_t packed_dims() const noexcept {
        return (static_cast<std::uint32_t>(w_) << 16u) | static_cast<std::uint32_t>(h_);
    }

    [[nodiscard]] constexpr std::uint32_t* data() noexcept { return pixels_; }
    [[nodiscard]] constexpr const std::uint32_t* data() const noexcept { return pixels_; }

    [[nodiscard]] constexpr Slice<const std::uint32_t> pixels() const noexcept {
        return {pixels_, static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_)};
    }

    // C++23/26 multidimensional subscript [y, x]: eliminates double bounds checks
    // and callback wrappers while enforcing bounds via C++26 Contracts on host.
    [[nodiscard]] constexpr std::uint32_t& operator[](int y, int x) noexcept
        PW_PRE(x >= 0 && x < w_ && y >= 0 && y < h_) {
        return pixels_[static_cast<std::size_t>(y) * static_cast<std::size_t>(w_)
                       + static_cast<std::size_t>(x)];
    }

    [[nodiscard]] constexpr const std::uint32_t& operator[](int y, int x) const noexcept
        PW_PRE(x >= 0 && x < w_ && y >= 0 && y < h_) {
        return pixels_[static_cast<std::size_t>(y) * static_cast<std::size_t>(w_)
                       + static_cast<std::size_t>(x)];
    }

    [[nodiscard]] constexpr Slice<std::uint32_t> row(int y) noexcept
        PW_PRE(y >= 0 && y < h_) {
        return {pixels_ + static_cast<std::size_t>(y) * static_cast<std::size_t>(w_),
                static_cast<std::size_t>(w_)};
    }

    constexpr void clear() noexcept {
        const std::size_t n = static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_);
        for (std::size_t i = 0u; i < n; ++i) {
            pixels_[i] = 0u;
        }
    }

    // Portrait-aware resize with mobile chrome hysteresis.
    // Guards float->int conversion before casting to prevent float-cast-overflow UB
    // on extreme aspect ratios (e.g. (1, INT_MAX)), matching Rust/Wasm semantics.
    constexpr ResizeResult resize(int vw, int vh) noexcept {
        if (vw < 1) vw = 1;
        if (vh < 1) vh = 1;

        const float aspect = static_cast<float>(vw) / static_cast<float>(vh);
        int w = BASE_W;
        int h = BASE_H;

        if (aspect < static_cast<float>(BASE_W) / static_cast<float>(BASE_H)) {
            w = clamp_i(round_i(sqrt_f(static_cast<float>(BASE_PIXELS) * aspect)), 128, MAX_W);
            const float hf = static_cast<float>(w) / aspect;
            if (!(hf <= static_cast<float>(MAX_H))) {
                h = MAX_H;
                const float wf = static_cast<float>(h) * aspect;
                w = (wf < 64.0f) ? 64 : clamp_i(round_i(wf), 64, MAX_W);
            } else {
                h = round_i(hf);
                if (h > MAX_H) {
                    h = MAX_H;
                    w = clamp_i(round_i(static_cast<float>(h) * aspect), 64, MAX_W);
                }
            }
            w &= ~1;
            h &= ~1;
        }

        if (w < 64 || h < 64 || w > MAX_W || h > MAX_H
            || static_cast<std::size_t>(w) * static_cast<std::size_t>(h) > MAX_PIXELS) {
            w = BASE_W;
            h = BASE_H;
        }

        // Absorb small mobile browser chrome height shifts without reallocating canvas.
        if (ready_ && abs_i(w - w_) <= 8 && abs_i(h - h_) <= 16) {
            return {packed_dims(), false};
        }

        const bool changed = (w != w_) || (h != h_);
        if (changed) {
            w_ = w;
            h_ = h;
        }
        ready_ = true;
        return {packed_dims(), changed};
    }

    constexpr void put_px(int x, int y, int r, int g, int b) noexcept {
        if (x < 0 || x >= w_ || y < 0 || y >= h_) {
            return;
        }
        (*this)[y, x] = Abgr::from_scanned_rgb(r, g, b, scan_factor(y)).value;
    }

    PW_ATTR_ALWAYS_INLINE constexpr void put_px(int x, int y, Rgb col) noexcept {
        put_px(x, y, col.r, col.g, col.b);
    }

    constexpr void blend_add(int x, int y, int ar, int ag, int ab) noexcept {
        if (x < 0 || x >= w_ || y < 0 || y >= h_) {
            return;
        }
        std::uint32_t& slot = (*this)[y, x];
        slot = Abgr{slot}.blend_add(ar, ag, ab).value;
    }

    PW_ATTR_ALWAYS_INLINE constexpr void blend_add(int x, int y, Rgb add) noexcept {
        blend_add(x, y, add.r, add.g, add.b);
    }

    constexpr void blend_alpha(int x, int y, int sr, int sg, int sb, float a) noexcept {
        if (x < 0 || x >= w_ || y < 0 || y >= h_ || a <= 0.0f || is_nan_f(a)) {
            return;
        }
        std::uint32_t& slot = (*this)[y, x];
        slot = Abgr{slot}.blend_alpha(sr, sg, sb, a).value;
    }

    PW_ATTR_ALWAYS_INLINE constexpr void blend_alpha(int x, int y, Rgb src, float a) noexcept {
        blend_alpha(x, y, src.r, src.g, src.b, a);
    }

    constexpr void draw_hline(int x0, int x1, int y, int r, int g, int b) noexcept {
        if (y < 0 || y >= h_) {
            return;
        }
        if (x0 > x1) {
            const int tmp = x0;
            x0 = x1;
            x1 = tmp;
        }
        if (x1 < 0 || x0 >= w_) {
            return;
        }
        const int xs = max_i(x0, 0);
        const int xe = min_i(x1, w_ - 1);
        const std::uint32_t col = Abgr::from_scanned_rgb(r, g, b, scan_factor(y)).value;
        std::uint32_t* dst = pixels_ + static_cast<std::size_t>(y) * static_cast<std::size_t>(w_);
        for (int x = xs; x <= xe; ++x) {
            dst[x] = col;
        }
    }

    PW_ATTR_ALWAYS_INLINE constexpr void draw_hline(int x0, int x1, int y, Rgb col) noexcept {
        draw_hline(x0, x1, y, col.r, col.g, col.b);
    }

private:
    std::uint32_t* const pixels_;
    int w_ = BASE_W;
    int h_ = BASE_H;
    bool ready_ = false;
};

} // namespace pw
