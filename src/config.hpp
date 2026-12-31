#pragma once

#if __STDC_HOSTED__ && !defined(__wasm__)
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <version>
#else
#include <stddef.h>
#include <stdint.h>
#endif

// C++26 Contracts (P2900R14) gated via standard feature-test macro.
// Active on GCC 16+ with `-std=c++26 -fcontracts`; expands to nothing on
// freestanding wasm32 `-Oz` builds (zero runtime or code-size overhead).
#if defined(__cpp_contracts) && __cpp_contracts >= 202502L
#define PW_PRE(...) pre(__VA_ARGS__)
#define PW_POST(...) post(__VA_ARGS__)
#define PW_CONTRACT_ASSERT(...) contract_assert(__VA_ARGS__)
#else
#define PW_PRE(...)
#define PW_POST(...)
#define PW_CONTRACT_ASSERT(...) ((void)0)
#endif

namespace pw {

#if __STDC_HOSTED__ && !defined(__wasm__)
static_assert(std::endian::native == std::endian::little,
              "Packed 0xAABBGGRR Canvas ImageData requires a little-endian target");
#else
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__,
              "Packed 0xAABBGGRR Canvas ImageData requires a little-endian target");
#endif

// Base framebuffer & adaptive viewport bounds.
inline constexpr int BASE_W = 320;
inline constexpr int BASE_H = 180;
inline constexpr int BASE_HORIZON = 104;
inline constexpr float BASE_GROUND_H = static_cast<float>(BASE_H - BASE_HORIZON);
inline constexpr int BASE_PIXELS = BASE_W * BASE_H;

inline constexpr int MAX_W = 320;
inline constexpr int MAX_H = 420;
inline constexpr size_t MAX_PIXELS = 65'536;

// Simulation & scene constants.
inline constexpr float MIN_FRAME_DT = 0.014f;
inline constexpr float TIME_WRAP_THRESHOLD = 45'045.0f;
inline constexpr float TIME_WRAP_SPAN = 45'000.0f;

inline constexpr int NUM_STARS = 150;
inline constexpr int NUM_BLOCK_ROWS = 15;
inline constexpr int NUM_BIRDS = 7;
inline constexpr int NUM_SNOW = 72;
inline constexpr int NUM_CLOUDS = 8;

inline constexpr float CYCLE_LEN = 45.0f;
inline constexpr float TRAVEL_SPEED = 3.8f;
inline constexpr float BLOCK_SPACING = 2.45f;
inline constexpr float DEPTH_BASE = 26.0f;
inline constexpr float GROUND_X_SCALE = 0.042f;
inline constexpr float BLOCK_X_SCALE = 1.0f / (DEPTH_BASE * GROUND_X_SCALE);

// Freestanding-safe constexpr bit_cast (uses std::bit_cast on hosted builds,
// __builtin_bit_cast on bare-metal wasm32 without host STL headers).
template <typename To, typename From>
[[nodiscard]] constexpr To bit_cast(const From& src) noexcept {
    static_assert(sizeof(To) == sizeof(From), "bit_cast requires equal object sizes");
#if __STDC_HOSTED__ && !defined(__wasm__)
    return std::bit_cast<To>(src);
#else
    return __builtin_bit_cast(To, src);
#endif
}

// Lightweight freestanding span for framebuffer rows and slices.
template <typename T>
struct Slice {
    T* data = nullptr;
    size_t size = 0;

    [[nodiscard]] constexpr T* begin() const noexcept { return data; }
    [[nodiscard]] constexpr T* end() const noexcept { return data + size; }
    [[nodiscard]] constexpr bool empty() const noexcept { return size == 0; }

    [[nodiscard]] constexpr T& operator[](size_t i) const noexcept PW_PRE(i < size) {
        return data[i];
    }

#if __STDC_HOSTED__ && !defined(__wasm__)
    [[nodiscard]] constexpr std::span<T> as_std_span() const noexcept {
        return std::span<T>{data, size};
    }
#endif
};

} // namespace pw
