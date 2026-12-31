// Freestanding WebAssembly Core 1.0 entry point (C++26 -> wasm32).
//
// Exports the exact 5-function C ABI expected by template.html:
//   get_fb, resize, on_ptr, on_key, tick
//
// Memory layout invariants:
//   - g_storage (256 KiB) and g_sim live in .bss -> 0 bytes in demo.wasm Data.
//   - g_fb is constinit valid (320x180) from birth -> zero ensure_dims() checks.
//   - Zero dynamic allocation -> WebAssembly linear memory never grows, keeping
//     the JS zero-copy Uint8ClampedArray/ImageData view permanently valid.

#include "engine.hpp"

#if defined(__wasm__)
#  define PW_WASM_EXPORT(name) __attribute__((visibility("default"), export_name(name)))
#else
#  define PW_WASM_EXPORT(name) __attribute__((visibility("default")))
#endif

// Freestanding memory primitives for -nostdlib builds (stripped by --gc-sections
// whenever LLVM emits no out-of-line calls).
extern "C" void* memcpy(void* dst, const void* src, std::size_t n) {
    auto* d = static_cast<unsigned char*>(dst);
    const auto* s = static_cast<const unsigned char*>(src);
    while (n-- > 0u) {
        *d++ = *s++;
    }
    return dst;
}

extern "C" void* memset(void* dst, int v, std::size_t n) {
    auto* d = static_cast<unsigned char*>(dst);
    const auto byte = static_cast<unsigned char>(v);
    while (n-- > 0u) {
        *d++ = byte;
    }
    return dst;
}

namespace {

// Separate .bss allocations keep both the 256 KiB pixel buffer and SimState
// completely out of the .wasm Data section (only g_fb's 16-byte header sits in .data).
alignas(16) pw::FramebufferStorage g_storage;
constinit pw::SimState g_sim{};
constinit pw::Framebuffer g_fb{g_storage.pixels};

} // namespace

extern "C" {

PW_WASM_EXPORT("get_fb")
std::uint32_t* get_fb() noexcept {
    return g_fb.data();
}

PW_WASM_EXPORT("resize")
std::uint32_t resize(int vw, int vh) noexcept {
    const auto res = g_fb.resize(vw, vh);
    if (res.changed) {
        g_sim.mark_dirty();
    }
    return res.packed_dims;
}

PW_WASM_EXPORT("on_ptr")
void on_ptr(int kind, int id, float x, float y, float vw, float vh) noexcept {
    g_sim.on_ptr(kind, id, x, y, vw, vh);
}

PW_WASM_EXPORT("on_key")
void on_key(int dir, int down) noexcept {
    g_sim.on_key(dir, down);
}

PW_WASM_EXPORT("tick")
int tick(float dt) noexcept {
    return pw::tick_engine(g_fb, g_sim, dt);
}

} // extern "C"
