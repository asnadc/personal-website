#pragma once

// Freestanding-safe core configuration, C++26 feature-test bridges, and
// compile-time invariants for the asnadc.com procedural Wasm engine.

#if defined(__STDC_HOSTED__) && __STDC_HOSTED__ == 1
#  include <bit>
#  include <cstddef>
#  include <cstdint>
#  include <version>
#elif __has_include(<cstddef>) && __has_include(<cstdint>)
#  include <cstddef>
#  include <cstdint>
#else
#  include <stddef.h>
#  include <stdint.h>
namespace std {
using ::int8_t;
using ::uint8_t;
using ::int16_t;
using ::uint16_t;
using ::int32_t;
using ::uint32_t;
using ::int64_t;
using ::uint64_t;
using ::size_t;
using ::ptrdiff_t;
} // namespace std
#endif

// C++26 Contracts (P2900, active on GCC 16 with -std=c++26 -fcontracts).
// On freestanding Wasm builds without -fcontracts, expands to nothing (0 B).
#if defined(__cpp_contracts) && __cpp_contracts >= 202502L
#  define PW_PRE(...) pre(__VA_ARGS__)
#  define PW_POST(...) post(__VA_ARGS__)
#  define PW_CONTRACT_ASSERT(...) contract_assert(__VA_ARGS__)
#else
#  define PW_PRE(...)
#  define PW_POST(...)
#  define PW_CONTRACT_ASSERT(...) ((void)0)
#endif

// C++26 Deleted Function with Reason (P2573R2, active on GCC 16 & Clang 23).
#if defined(__cpp_deleted_function) && __cpp_deleted_function >= 202403L
#  define PW_DELETE_REASON(msg) = delete(msg)
#else
#  define PW_DELETE_REASON(msg) = delete
#endif

// Force zero-spill expansion of designated-initializer forwarding wrappers so
// structs are unpacked into Wasm registers instead of linear-memory stack frames.
#if defined(__GNUC__) || defined(__clang__)
#  define PW_ATTR_ALWAYS_INLINE [[gnu::always_inline]]
#  define PW_ALWAYS_INLINE [[gnu::always_inline]] inline
#else
#  define PW_ATTR_ALWAYS_INLINE
#  define PW_ALWAYS_INLINE inline
#endif

// Verify little-endian memory layout required by Canvas ImageData ABGR packing.
#if defined(__STDC_HOSTED__) && __STDC_HOSTED__ == 1
static_assert(std::endian::native == std::endian::little,
              "Canvas ImageData ABGR pixel layout requires little-endian byte order");
#elif defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__)
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__,
              "Canvas ImageData ABGR pixel layout requires little-endian byte order");
#endif

static_assert(sizeof(float) == 4 && sizeof(std::uint32_t) == 4,
              "IEEE-754 32-bit float and 32-bit pixel words are required");

namespace pw {

// Framebuffer baseline & adaptive portrait limits (matching JS bridge contract).
inline constexpr int BASE_W = 320;
inline constexpr int BASE_H = 180;
inline constexpr int BASE_HORIZON = 104;
inline constexpr float BASE_GROUND_H = static_cast<float>(BASE_H - BASE_HORIZON);
inline constexpr int BASE_PIXELS = BASE_W * BASE_H;

inline constexpr int MAX_W = 320;
inline constexpr int MAX_H = 420;
inline constexpr std::size_t MAX_PIXELS = 65'536u;

// Scene & procedural world constants.
inline constexpr int NUM_STARS = 150;
inline constexpr int NUM_BLOCK_ROWS = 15;
inline constexpr int NUM_BIRDS = 7;
inline constexpr int NUM_SNOW = 72;
inline constexpr int NUM_CLOUDS = 8;

inline constexpr float PI = 3.14159265358979323846f;
inline constexpr float TAU = 6.28318530717958647692f;
inline constexpr float FRAC_PI_2 = 1.57079632679489661923f;

inline constexpr float CYCLE_LEN = 45.0f;
inline constexpr float TRAVEL_SPEED = 3.8f;
inline constexpr float BLOCK_SPACING = 2.45f;
inline constexpr float DEPTH_BASE = 26.0f;
inline constexpr float GROUND_X_SCALE = 0.042f;
inline constexpr float BLOCK_X_SCALE = 1.0f / (DEPTH_BASE * GROUND_X_SCALE);

// Freestanding-safe bit_cast (uses std::bit_cast on hosted builds, compiler
// builtin on bare-metal wasm32 without pulling libstdc++ headers).
template <typename To, typename From>
[[nodiscard]] constexpr To bit_cast(const From& src) noexcept {
    static_assert(sizeof(To) == sizeof(From), "bit_cast requires equal sizes");
#if defined(__STDC_HOSTED__) && __STDC_HOSTED__ == 1
    return std::bit_cast<To>(src);
#else
    return __builtin_bit_cast(To, src);
#endif
}

// Lightweight freestanding non-owning contiguous span (zero STL dependency).
template <typename T>
class Slice {
public:
    constexpr Slice() noexcept = default;
    constexpr Slice(T* ptr, std::size_t len) noexcept : data_(ptr), size_(len) {}

    [[nodiscard]] constexpr T* data() const noexcept { return data_; }
    [[nodiscard]] constexpr std::size_t size() const noexcept { return size_; }
    [[nodiscard]] constexpr bool empty() const noexcept { return size_ == 0u; }

    [[nodiscard]] constexpr T* begin() const noexcept { return data_; }
    [[nodiscard]] constexpr T* end() const noexcept { return data_ + size_; }

    [[nodiscard]] constexpr T& operator[](std::size_t idx) const noexcept
        PW_PRE(idx < size_) {
        return data_[idx];
    }

private:
    T* data_ = nullptr;
    std::size_t size_ = 0u;
};

} // namespace pw
