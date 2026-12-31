#pragma once

// Self-contained procedural engine with zero global state, zero UnsafeCell,
// and decoupled .bss framebuffer storage (valid 320x180 dimensions from birth,
// eliminating zeroed()/ensure_dims() workarounds).

#include "config.hpp"
#include "fb.hpp"
#include "input.hpp"
#include "layers/pipeline.hpp"
#include "scene.hpp"

namespace pw {

[[nodiscard]] inline int tick_engine(Framebuffer& fb, SimState& sim, float dt) noexcept {
    if (!sim.advance(dt)) {
        return 0;
    }
    const FrameCtx ctx = FrameCtx::make(
        fb.width(), fb.height(), sim.elapsed, sim.journey_t, sim.steer, sim.throttle
    );
    layers::render_journey(ctx, fb);
    return 1;
}

class Engine {
public:
    constexpr explicit Engine(std::uint32_t* storage) noexcept
        PW_PRE(storage != nullptr)
        : fb_(storage) {}

    Engine(const Engine&)
        PW_DELETE_REASON("Engine binds mutable backing storage; pass by reference");
    Engine& operator=(const Engine&)
        PW_DELETE_REASON("Engine binds mutable backing storage; pass by reference");

    [[nodiscard]] constexpr Framebuffer& fb() noexcept { return fb_; }
    [[nodiscard]] constexpr const Framebuffer& fb() const noexcept { return fb_; }

    [[nodiscard]] constexpr SimState& sim() noexcept { return sim_; }
    [[nodiscard]] constexpr const SimState& sim() const noexcept { return sim_; }

    [[nodiscard]] constexpr std::uint32_t* fb_ptr() noexcept { return fb_.data(); }

    [[nodiscard]] constexpr std::uint32_t resize(int vw, int vh) noexcept {
        const auto res = fb_.resize(vw, vh);
        if (res.changed) {
            sim_.mark_dirty();
        }
        return res.packed_dims;
    }

    constexpr void on_ptr(int kind, int id, float x, float y, float vw, float vh) noexcept {
        sim_.on_ptr(kind, id, x, y, vw, vh);
    }

    constexpr void on_key(int dir, int down) noexcept {
        sim_.on_key(dir, down);
    }

    [[nodiscard]] inline int tick(float dt) noexcept {
        return tick_engine(fb_, sim_, dt);
    }

private:
    Framebuffer fb_;
    SimState sim_{};
};

// Convenience owner for host tests / multiple isolated engine instances.
class OwnedEngine {
public:
    constexpr OwnedEngine() noexcept : engine_(storage_.pixels) {}

    OwnedEngine(const OwnedEngine&)
        PW_DELETE_REASON("OwnedEngine contains 256 KiB FramebufferStorage");
    OwnedEngine& operator=(const OwnedEngine&)
        PW_DELETE_REASON("OwnedEngine contains 256 KiB FramebufferStorage");

    [[nodiscard]] constexpr Engine& operator*() noexcept { return engine_; }
    [[nodiscard]] constexpr Engine* operator->() noexcept { return &engine_; }
    [[nodiscard]] constexpr const Engine* operator->() const noexcept { return &engine_; }

private:
    FramebufferStorage storage_{};
    Engine engine_;
};

} // namespace pw
