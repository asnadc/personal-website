#pragma once

#include "color.hpp"
#include "config.hpp"
#include "math.hpp"

namespace pw {

struct ResizeResult {
    uint32_t packed_dims = 0;
    bool changed = false;
};

// Zero-initialized backing storage kept separate so static Wasm buffers live
// 100% in .bss (0 bytes in the .wasm Data section) while Framebuffer itself
// starts in a permanently valid (BASE_W x BASE_H) state with no ensure_dims().
struct FramebufferStorage {
    alignas(16) uint32_t pixels[MAX_PIXELS]{};
};

class Framebuffer {
public:
    constexpr explicit Framebuffer(uint32_t* storage) noexcept PW_PRE(storage != nullptr)
        : pixels_(storage) {}

    [[nodiscard]] constexpr int width() const noexcept { return w_; }
    [[nodiscard]] constexpr int height() const noexcept { return h_; }

    [[nodiscard]] constexpr uint32_t packed_dims() const noexcept {
        return (static_cast<uint32_t>(w_) << 16) | static_cast<uint32_t>(h_);
    }

    [[nodiscard]] constexpr uint32_t* data() noexcept { return pixels_; }
    [[nodiscard]] constexpr const uint32_t* data() const noexcept { return pixels_; }

    [[nodiscard]] constexpr Slice<const uint32_t> as_slice() const noexcept {
        return {pixels_, static_cast<size_t>(w_) * static_cast<size_t>(h_)};
    }

    [[nodiscard]] constexpr Slice<uint32_t> row(int y) noexcept PW_PRE(y >= 0 && y < h_) {
        return {pixels_ + static_cast<size_t>(y) * static_cast<size_t>(w_),
                static_cast<size_t>(w_)};
    }

    // C++23/26 multidimensional subscript operator for direct 2D pixel access.
    [[nodiscard]] constexpr uint32_t& operator[](int y, int x) noexcept
        PW_PRE(x >= 0 && x < w_ && y >= 0 && y < h_) {
        return pixels_[static_cast<size_t>(y) * static_cast<size_t>(w_) + static_cast<size_t>(x)];
    }

    [[nodiscard]] constexpr const uint32_t& operator[](int y, int x) const noexcept
        PW_PRE(x >= 0 && x < w_ && y >= 0 && y < h_) {
        return pixels_[static_cast<size_t>(y) * static_cast<size_t>(w_) + static_cast<size_t>(x)];
    }

    void clear() noexcept {
        for (size_t i = 0; i < MAX_PIXELS; ++i) {
            pixels_[i] = 0;
        }
    }

    // Recompute portrait-aware framebuffer dimensions with mobile chrome hysteresis.
    // Guarded against float-cast-overflow for extreme aspect ratios such as (1, INT_MAX).
    ResizeResult resize(int vw, int vh) noexcept {
        vw = max_i(vw, 1);
        vh = max_i(vh, 1);
        const float aspect = static_cast<float>(vw) / static_cast<float>(vh);

        int w = BASE_W;
        int h = BASE_H;
        if (aspect < static_cast<float>(BASE_W) / static_cast<float>(BASE_H)) {
            w = clamp_i(round_i(sqrt_f(static_cast<float>(BASE_PIXELS) * aspect)), 128, MAX_W);
            const float hf = static_cast<float>(w) / aspect;
            // Check float bound BEFORE converting to int to eliminate float-cast-overflow UB.
            if (!(hf <= static_cast<float>(MAX_H))) {
                h = MAX_H;
                w = clamp_i(round_i(static_cast<float>(h) * aspect), 64, MAX_W);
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

        if (w < 64 || h < 64 || w > MAX_W || h > MAX_H ||
            w * h > static_cast<int>(MAX_PIXELS)) {
            w = BASE_W;
            h = BASE_H;
        }

        // Absorb small mobile browser chrome height shifts without reallocating canvas.
        if (ready_ && abs_diff_i(w, w_) <= 8u && abs_diff_i(h, h_) <= 16u) {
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

    void put_px(int x, int y, int r, int g, int b) noexcept {
        if (x < 0 || x >= w_ || y < 0 || y >= h_) return;
        (*this)[y, x] = Abgr::from_scanned_rgb(r, g, b, scan_factor(y)).raw;
    }

    void put_px(int x, int y, Rgb c) noexcept {
        put_px(x, y, c.r, c.g, c.b);
    }

    void blend_add(int x, int y, int ar, int ag, int ab) noexcept {
        if (x < 0 || x >= w_ || y < 0 || y >= h_) return;
        uint32_t& slot = (*this)[y, x];
        slot = Abgr{slot}.blend_add(ar, ag, ab).raw;
    }

    void blend_alpha(int x, int y, int sr, int sg, int sb, float a) noexcept {
        if (x < 0 || x >= w_ || y < 0 || y >= h_ || a <= 0.0f || is_nan_f(a)) return;
        uint32_t& slot = (*this)[y, x];
        slot = Abgr{slot}.blend_alpha(sr, sg, sb, a).raw;
    }

    void draw_hline(int x0, int x1, int y, int r, int g, int b) noexcept {
        if (y < 0 || y >= h_) return;
        if (x0 > x1) {
            const int tmp = x0;
            x0 = x1;
            x1 = tmp;
        }
        if (x1 < 0 || x0 >= w_) return;
        const int start = max_i(x0, 0);
        const int end = min_i(x1, w_ - 1);
        const uint32_t col = Abgr::from_scanned_rgb(r, g, b, scan_factor(y)).raw;
        uint32_t* dst = pixels_ + static_cast<size_t>(y) * static_cast<size_t>(w_);
        for (int x = start; x <= end; ++x) {
            dst[x] = col;
        }
    }

    void draw_hline(int x0, int x1, int y, Rgb c) noexcept {
        draw_hline(x0, x1, y, c.r, c.g, c.b);
    }

private:
    uint32_t* pixels_;
    int w_ = BASE_W;
    int h_ = BASE_H;
    bool ready_ = false;
};

} // namespace pw
