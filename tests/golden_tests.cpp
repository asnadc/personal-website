// Comprehensive C++26 verification & bit-exact golden oracle test suite
// for the asnadc.com procedural Wasm engine.
//
// Run on GCC 16 (full C++26 Reflection + Contracts + Hardening + ASan/UBSan):
//   g++ -std=c++26 -freflection -fcontracts -O2 -g -ffp-contract=off
//       -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror
//       -D_GLIBCXX_ASSERTIONS
//       -fsanitize=address,undefined,float-cast-overflow,float-divide-by-zero
//       -fno-sanitize-recover=all tests/golden_tests.cpp -o /tmp/golden_gcc26
//
// Run on Clang 23 (cross-compiler + ASan/UBSan):
//   clang++ -std=c++26 -O2 -g -ffp-contract=off
//       -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror
//       -fsanitize=address,undefined,float-cast-overflow,float-divide-by-zero
//       -fno-sanitize-recover=all tests/golden_tests.cpp -o /tmp/golden_clang26

#include <cstdint>
#include <cstdio>
#include <limits>
#include <type_traits>
#include <version>

#if defined(__cpp_impl_reflection)
#  include <meta>
#endif

#if defined(__cpp_lib_saturation_arithmetic)
#  include <numeric>
#endif

#include "../src/engine.hpp"

// ============================================================================
// 1. Compile-time static_assert proofs (zero runtime cost)
// ============================================================================

static_assert(pw::bit_cast<std::uint32_t>(pw::fast_sin(0.0f)) == 0x0000'0000u);
static_assert(pw::bit_cast<std::uint32_t>(pw::fast_sin(0.5f)) == 0x3EF5'6A9Au);
static_assert(pw::bit_cast<std::uint32_t>(pw::fast_sin(pw::FRAC_PI_2)) == 0x3F7F'FFFEu);
static_assert(pw::bit_cast<std::uint32_t>(pw::fast_sin(pw::PI)) == 0x34C6'6668u);
static_assert(pw::bit_cast<std::uint32_t>(pw::fast_sin(-2.3f)) == 0xBF3F'17B5u);
static_assert(pw::bit_cast<std::uint32_t>(pw::fast_sin(100.0f)) == 0xBF01'A343u);
static_assert(pw::bit_cast<std::uint32_t>(pw::fast_sin(-1000.5f)) == 0xBF7E'CC43u);

static_assert(pw::bit_cast<std::uint32_t>(pw::sqrt_f(-1.0f)) == 0x0000'0000u);
static_assert(pw::bit_cast<std::uint32_t>(pw::sqrt_f(0.25f)) == 0x3F00'0000u);
static_assert(pw::bit_cast<std::uint32_t>(pw::sqrt_f(2.0f)) == 0x3FB5'04F3u);
static_assert(pw::bit_cast<std::uint32_t>(pw::sqrt_f(57'600.0f)) == 0x4370'0000u);
static_assert(pw::bit_cast<std::uint32_t>(pw::sqrt_f(12'345.678f)) == 0x42DE'38E3u);

static_assert(pw::hash_u32(0x0000'0000u) == 0x0000'0000u);
static_assert(pw::hash_u32(0x0000'0001u) == 0x6889'90C0u);
static_assert(pw::hash_u32(0x0000'002Au) == 0x1727'33C2u);
static_assert(pw::hash_u32(0xDEAD'BEEFu) == 0xE628'C683u);
static_assert(pw::hash_u32(0xFFFF'FFFFu) == 0x6768'824Au);

static_assert(pw::Abgr::from_rgb(0x12, 0x34, 0x56).value == 0xFF56'3412u);
static_assert(pw::Abgr::from_rgb(-50, 300, 128).value == 0xFF80'FF00u);
static_assert(pw::apply_scan(-10, 7) == 0);
static_assert(pw::apply_scan(255, 7) == ((255 * 7) >> 3));

constexpr auto kValleyCtx = pw::FrameCtx::make(320, 180, 8.0f, 8.0f, 0.0f, 0.0f);
static_assert(kValleyCtx.horizon == 104);
static_assert(pw::bit_cast<std::uint32_t>(kValleyCtx.curve) == 0x3FB8'F0FCu);
static_assert(pw::bit_cast<std::uint32_t>(kValleyCtx.curve_drift) == 0x3FED'0123u);
static_assert(pw::bit_cast<std::uint32_t>(kValleyCtx.sun_x) == 0x4362'BDF5u);
static_assert(kValleyCtx.fog == pw::Rgb{8, 46, 76});

static_assert(!std::is_copy_constructible_v<pw::FramebufferStorage>);
static_assert(!std::is_copy_constructible_v<pw::Framebuffer>);
static_assert(!std::is_copy_constructible_v<pw::Engine>);
static_assert(!std::is_copy_constructible_v<pw::OwnedEngine>);

namespace {

int g_failures = 0;

void fail(const char* file, int line, const char* expr) {
    std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expr);
    ++g_failures;
}

void fail_hash(const char* label, std::uint64_t got, std::uint64_t exp) {
    std::fprintf(
        stderr,
        "HASH MISMATCH [%s]: got=0x%016llx expected=0x%016llx\n",
        label,
        static_cast<unsigned long long>(got),
        static_cast<unsigned long long>(exp)
    );
    ++g_failures;
}

#define CHECK(...) do { if (!(__VA_ARGS__)) { fail(__FILE__, __LINE__, #__VA_ARGS__); } } while (false)

[[nodiscard]] std::uint32_t fbits(float x) noexcept {
    return pw::bit_cast<std::uint32_t>(x);
}

[[nodiscard]] std::uint64_t fnv1a_fb(const pw::Framebuffer& fb) noexcept {
    std::uint64_t h = 14'695'981'039'346'656'037ULL;
    const auto px = fb.pixels();
    for (std::size_t i = 0u; i < px.size(); ++i) {
        const std::uint32_t v = px[i];
        for (unsigned shift = 0u; shift < 32u; shift += 8u) {
            h ^= static_cast<std::uint64_t>((v >> shift) & 0xFFu);
            h *= 1'099'511'628'211ULL;
        }
    }
    return h;
}

#if defined(__cpp_impl_reflection)
template <typename T>
int audit_finite_floats(const T& obj) {
    constexpr auto ctx = std::meta::access_context::current();
    int float_fields = 0;
    template for (constexpr auto mem : std::define_static_array(
                      std::meta::nonstatic_data_members_of(^^T, ctx))) {
        using FieldT = [:std::meta::type_of(mem):];
        if constexpr (std::is_same_v<FieldT, float>) {
            const float val = obj.[:mem:];
            if (!pw::is_finite_f(val)) {
                constexpr auto name = std::meta::identifier_of(mem);
                std::fprintf(stderr, "REFLECTION AUDIT FAIL: non-finite float field `%.*s`\n",
                             static_cast<int>(name.size()), name.data());
                ++g_failures;
            }
            ++float_fields;
        } else if constexpr (std::is_same_v<FieldT, pw::BiomeWeights>) {
            float_fields += audit_finite_floats(obj.[:mem:]);
        }
    }
    return float_fields;
}

template <typename E>
consteval std::size_t count_enumerators() {
    return std::meta::enumerators_of(^^E).size();
}
#endif

// ============================================================================
// 2. Unit tests: math, color, framebuffer, input, scene
// ============================================================================

void test_math_and_color() {
    const float nan_v = std::numeric_limits<float>::quiet_NaN();
    const float inf_v = std::numeric_limits<float>::infinity();

    CHECK(pw::is_nan_f(nan_v));
    CHECK(!pw::is_finite_f(nan_v));
    CHECK(!pw::is_finite_f(inf_v));
    CHECK(!pw::is_finite_f(-inf_v));
    CHECK(pw::is_finite_f(0.0f));
    CHECK(fbits(pw::sqrt_f(nan_v)) == 0x0000'0000u);

    CHECK(pw::floor_i(2.9f) == 2);
    CHECK(pw::floor_i(-2.1f) == -3);
    CHECK(pw::floor_i(-2.0f) == -2);
    CHECK(pw::round_i(2.5f) == 3);
    CHECK(pw::round_i(-2.6f) == -3);
    CHECK(pw::clamp_i(-5, 0, 10) == 0);
    CHECK(pw::clamp_i(15, 0, 10) == 10);
    CHECK(pw::clamp_i(7, 0, 10) == 7);
    CHECK(pw::abs_f(pw::wrap_f(46.5f, 45.0f) - 1.5f) < 1e-6f);
    CHECK(pw::abs_f(pw::wrap_f(-1.5f, 45.0f) - 43.5f) < 1e-6f);
    CHECK(pw::smoothstep(10.0f, 20.0f, 5.0f) == 0.0f);
    CHECK(pw::smoothstep(10.0f, 20.0f, 25.0f) == 1.0f);
    CHECK(pw::smoothstep(10.0f, 20.0f, 15.0f) == 0.5f);
    CHECK(pw::rem_euclid(-1, 6) == 5);
    CHECK(pw::rem_euclid(6, 6) == 0);

    const auto base = pw::Abgr::from_rgb(100, 200, 50);
    CHECK(base.blend_add(200, 100, -80) == pw::Abgr::from_rgb(255, 255, 0));
    CHECK(base.blend_alpha(200, 100, 150, 0.5f) == pw::Abgr::from_rgb(150, 150, 100));

#if defined(__cpp_lib_saturation_arithmetic)
    constexpr int kSatVals[] = {-1000, -1, 0, 1, 127, 255, 256, 10000};
    for (int v : kSatVals) {
#  if __cpp_lib_saturation_arithmetic >= 202603L || (defined(_GLIBCXX_RELEASE) && _GLIBCXX_RELEASE >= 16)
        CHECK(pw::clamp255(v) == std::saturating_cast<std::uint8_t>(v));
#  else
        CHECK(pw::clamp255(v) == std::saturate_cast<std::uint8_t>(v));
#  endif
    }
#endif
}

void test_framebuffer() {
    struct ResizeCase { int vw, vh, exp_w, exp_h; };
    const ResizeCase cases[] = {
        {1920, 1080, 320, 180},
        {2560, 1080, 320, 180},
        {800, 800, 240, 240},
        {390, 844, 162, 352},
        {200, 1000, 84, 420},
        {1, 1, 240, 240},
        {0, -5, 240, 240},
        // Regression: extreme aspect ratios must not trigger float-cast-overflow UB
        {1, std::numeric_limits<int>::max(), 64, 420},
        {std::numeric_limits<int>::max(), 1, 320, 180},
    };

    pw::FramebufferStorage storage{};
    for (const auto& tc : cases) {
        pw::Framebuffer fb{storage.pixels};
        const auto res = fb.resize(tc.vw, tc.vh);
        CHECK((res.packed_dims >> 16u) == static_cast<std::uint32_t>(tc.exp_w));
        CHECK((res.packed_dims & 0xFFFFu) == static_cast<std::uint32_t>(tc.exp_h));
        CHECK(fb.width() == tc.exp_w);
        CHECK(fb.height() == tc.exp_h);
    }

    // Hysteresis check
    {
        pw::Framebuffer fb{storage.pixels};
        const auto r1 = fb.resize(390, 844);
        CHECK(r1.changed && fb.width() == 162 && fb.height() == 352);
        const auto r2 = fb.resize(390, 820);
        CHECK(!r2.changed && fb.width() == 162 && fb.height() == 352);
        const auto r3 = fb.resize(390, 600);
        CHECK(r3.changed && fb.width() == 192 && fb.height() == 296);
    }

    // Clipping, scanline, and 2D [y, x] indexing
    {
        pw::Framebuffer fb{storage.pixels};
        fb.clear();
        fb.put_px(-1, 0, 255, 255, 255);
        fb.put_px(pw::BASE_W, 0, 255, 255, 255);
        fb.blend_add(0, -1, 10, 10, 10);
        fb.blend_alpha(0, pw::BASE_H, 10, 10, 10, 0.5f);

        fb.put_px(2, 0, 160, 80, 40);
        fb.put_px(2, 1, 160, 80, 40);
        CHECK((fb[0, 2]) == pw::Abgr::from_rgb(160, 80, 40).value);
        CHECK((fb[1, 2]) == pw::Abgr::from_rgb(140, 70, 35).value);

        fb.draw_hline(4, -3, 0, 80, 40, 20);
        const auto expected = pw::Abgr::from_rgb(80, 40, 20).value;
        CHECK((fb[0, 0]) == expected);
        CHECK((fb[0, 4]) == expected);
        CHECK((fb[0, 5]) == 0u);

        fb.blend_add(0, 0, 20, 10, 5);
        CHECK((fb[0, 0]) == pw::Abgr::from_rgb(100, 50, 25).value);
        fb.blend_alpha(0, 0, 200, 150, 125, 0.5f);
        CHECK((fb[0, 0]) == pw::Abgr::from_rgb(150, 100, 75).value);
    }
}

void test_input_and_scene() {
    // 150-tick bit-exact simulation state oracle
    {
        pw::SimState sim{};
        int rendered = 0;

        sim.on_key(1, 1);
        sim.on_key(2, 1);
        for (int i = 0; i < 60; ++i) rendered += sim.advance(0.016f) ? 1 : 0;
        sim.on_key(1, 0);
        sim.on_key(2, 0);

        sim.on_ptr(0, 7, 500.0f, 400.0f, 1920.0f, 1080.0f);
        sim.on_ptr(1, 7, 300.0f, 520.0f, 1920.0f, 1080.0f);
        for (int i = 0; i < 60; ++i) rendered += sim.advance(0.016f) ? 1 : 0;
        sim.on_ptr(2, 7, 0.0f, 0.0f, 0.0f, 0.0f);

        for (int i = 0; i < 30; ++i) rendered += sim.advance(0.008f) ? 1 : 0;

        CHECK(rendered == 135);
        CHECK(fbits(sim.elapsed) == 0x400A'3D77u);
        CHECK(fbits(sim.journey_t) == 0x4055'36A6u);
        CHECK(fbits(sim.steer) == 0x3E6B'9F6Cu);
        CHECK(fbits(sim.throttle) == 0x3EAB'5680u);
    }

    // Regression: +/-INFINITY pointer coordinates must NEVER poison steer/throttle to NaN
    {
        const float inf_v = std::numeric_limits<float>::infinity();
        const float nan_v = std::numeric_limits<float>::quiet_NaN();
        pw::SimState sim{};
        sim.on_ptr(0, 1, inf_v, 10.0f, 390.0f, 844.0f);
        CHECK(!sim.drag_active);
        sim.on_ptr(0, 1, 100.0f, 100.0f, 390.0f, 844.0f);
        sim.on_ptr(1, 1, -inf_v, inf_v, 390.0f, 844.0f);
        CHECK(sim.advance(0.016f));
        CHECK(pw::is_finite_f(sim.steer) && pw::is_finite_f(sim.throttle));
        sim.on_ptr(0, 2, nan_v, 10.0f, 320.0f, 180.0f);
        CHECK(pw::is_finite_f(sim.steer));
    }

    // Biome partition of unity & FrameCtx oracle bits
    for (int step = -5; step <= 100; ++step) {
        const float t = static_cast<float>(step) * 0.9f;
        const auto w = pw::BiomeWeights::at(t);
        const float sum = w.valley + w.coast + w.alpine;
        CHECK(pw::abs_f(sum - 1.0f) < 1e-6f);
        CHECK(w.valley >= 0.0f && w.coast >= 0.0f && w.alpine >= 0.0f);
    }
    CHECK(pw::BiomeWeights::at(-10.0f) == pw::BiomeWeights::at(0.0f));

    const auto trans = pw::FrameCtx::make(320, 180, 13.0f, 13.0f, 0.2f, 0.0f);
    CHECK(fbits(trans.weights.valley) == 0x3F00'0000u);
    CHECK(fbits(trans.weights.coast) == 0x3F00'0000u);
    CHECK(fbits(trans.curve) == 0x3EAC'B28Au);
    CHECK(fbits(trans.curve_drift) == 0x401D'D9BAu);
    CHECK(fbits(trans.sun_x) == 0x435F'AAFEu);
    CHECK(trans.fog == pw::Rgb{31, 40, 72});

    const auto portrait = pw::FrameCtx::make(162, 352, 20.0f, 20.0f, 0.3f, 0.4f);
    CHECK(portrait.horizon == 203);
    CHECK(fbits(portrait.ground_h) == 0x4315'0000u);
    CHECK(fbits(portrait.w_scale) == 0x3F01'999Au);
    CHECK(fbits(portrait.sky_scale) == 0x3FF9'D89Eu);
    CHECK(fbits(portrait.cam_scale) == 0x4077'D968u);
    CHECK(fbits(portrait.weights.coast) == 0x3F80'0000u);
    CHECK(fbits(portrait.curve) == 0xBF8A'8AFAu);
    CHECK(fbits(portrait.curve_drift) == 0x4004'F073u);
    CHECK(fbits(portrait.sun_x) == 0x42E4'6F2Eu);
    CHECK(portrait.fog == pw::Rgb{54, 34, 68});
}

// ============================================================================
// 3. Layer-by-layer Coast (11) & Alpine (10) bit-exact oracle tests
// ============================================================================

void check_hash(const char* label, const pw::Framebuffer& fb, std::uint64_t expected) {
    const std::uint64_t got = fnv1a_fb(fb);
    if (got != expected) {
        fail_hash(label, got, expected);
    }
}

void test_coast_11_layers() {
    pw::FramebufferStorage storage{};
    pw::Framebuffer fb{storage.pixels};
    (void)fb.resize(1920, 1080);
    const auto c = pw::FrameCtx::make(fb.width(), fb.height(), 20.0f, 20.0f, 0.0f, 0.0f);

    pw::layers::draw_sky(c, fb);           check_hash("coast:sky",       fb, 0xF40E'D8E1'EB1A'A7E5ULL);
    pw::layers::draw_stars(c, fb);         check_hash("coast:stars",     fb, 0xEF4A'D9CE'0FE4'0D69ULL);
    pw::layers::draw_aurora(c, fb);        check_hash("coast:aurora",    fb, 0xEF4A'D9CE'0FE4'0D69ULL);
    pw::layers::draw_sunset_sun(c, fb);    check_hash("coast:sun",       fb, 0xA6AB'430A'BB56'3E4CULL);
    pw::layers::draw_clouds(c, fb);        check_hash("coast:clouds",    fb, 0x541F'1B60'783D'E3C6ULL);
    pw::layers::draw_mountains(c, fb);     check_hash("coast:mountains", fb, 0xFFB0'55B6'45F9'7BCBULL);
    pw::layers::draw_birds(c, fb);         check_hash("coast:birds",     fb, 0xB4F8'5411'DFC2'133CULL);
    pw::layers::draw_ground(c, fb);        check_hash("coast:ground",    fb, 0x3B66'3C7F'A686'E267ULL);
    pw::layers::draw_urban_blocks(c, fb);  check_hash("coast:urban",     fb, 0xE8B5'2C3C'69B4'82E6ULL);
    pw::layers::draw_snow(c, fb);          check_hash("coast:snow",      fb, 0xE8B5'2C3C'69B4'82E6ULL);
    pw::layers::draw_vehicle(c, fb);       check_hash("coast:vehicle",   fb, 0x3F5C'3AB7'7275'D786ULL);
}

void test_alpine_10_layers() {
    pw::FramebufferStorage storage{};
    pw::Framebuffer fb{storage.pixels};
    (void)fb.resize(1920, 1080);
    const auto c = pw::FrameCtx::make(fb.width(), fb.height(), 35.0f, 35.0f, 0.0f, 0.0f);

    pw::layers::draw_sky(c, fb);           check_hash("alpine:sky",       fb, 0x5BEA'8D54'6F2C'1E45ULL);
    pw::layers::draw_stars(c, fb);         check_hash("alpine:stars",     fb, 0x9920'BB0B'D3F5'992BULL);
    pw::layers::draw_aurora(c, fb);        check_hash("alpine:aurora",    fb, 0x208E'3A2D'7A9C'EF6AULL);
    pw::layers::draw_clouds(c, fb);        check_hash("alpine:clouds",    fb, 0x2DFB'835F'5FDC'8FEFULL);
    pw::layers::draw_mountains(c, fb);     check_hash("alpine:mountains", fb, 0x35F1'C278'0B78'A982ULL);
    pw::layers::draw_birds(c, fb);         check_hash("alpine:birds",     fb, 0x2385'999E'D9EE'8D74ULL);
    pw::layers::draw_ground(c, fb);        check_hash("alpine:ground",    fb, 0xBE0A'AFD4'4D17'9675ULL);
    pw::layers::draw_urban_blocks(c, fb);  check_hash("alpine:urban",     fb, 0x3D3F'254E'1B75'8602ULL);
    pw::layers::draw_snow(c, fb);          check_hash("alpine:snow",      fb, 0x3A16'F05F'3C3D'ED6AULL);
    pw::layers::draw_vehicle(c, fb);       check_hash("alpine:vehicle",   fb, 0xB54A'D021'825A'41D6ULL);
}

// ============================================================================
// 4. Full 12 Golden Frames + 150-tick Engine Simulation
// ============================================================================

void test_12_golden_frames() {
    struct GoldenScene {
        const char* name;
        int vw, vh;
        float t, jt, steer, thr;
        std::uint64_t expected;
    };

    const GoldenScene scenes[] = {
        {"intro_start",    1920, 1080,  0.05f,  0.05f,  0.00f,  0.00f, 0xACD2'8F81'4DFF'2194ULL},
        {"intro_morph",    1920, 1080,  1.50f,  1.50f,  0.00f,  0.00f, 0x8C09'D38D'FA1C'65C7ULL},
        {"valley",         1920, 1080,  8.00f,  8.00f,  0.00f,  0.00f, 0x0B71'9164'327B'1C76ULL},
        {"val_to_coast",   1920, 1080, 13.00f, 13.00f,  0.20f,  0.00f, 0x6425'173F'3A65'5FF6ULL},
        {"coast",          1920, 1080, 20.00f, 20.00f,  0.00f,  0.00f, 0x3F5C'3AB7'7275'D786ULL},
        {"coast_to_alp",   1920, 1080, 28.00f, 28.00f, -0.30f,  0.00f, 0xF224'3FCA'1157'BD6DULL},
        {"alpine",         1920, 1080, 35.00f, 35.00f,  0.00f,  0.00f, 0xB54A'D021'825A'41D6ULL},
        {"alp_to_val",     1920, 1080, 43.00f, 43.00f,  0.00f,  0.00f, 0x7ABE'F1AB'ECF0'0DE6ULL},
        {"steer_boost",    1920, 1080, 10.00f, 10.00f,  0.85f,  0.95f, 0x4DC3'F51F'AF98'279EULL},
        {"steer_brake",    1920, 1080, 22.00f, 22.00f, -0.75f, -0.85f, 0x179E'E627'B9B4'777AULL},
        {"portrait_coast",  390,  844, 20.00f, 20.00f,  0.30f,  0.40f, 0xFAC2'55C9'3171'0C53ULL},
        {"shooting_star",  1920, 1080,  7.75f,  7.75f,  0.00f,  0.00f, 0xD0FE'7B5C'CD9F'A652ULL},
    };

    pw::FramebufferStorage storage{};
    for (const auto& s : scenes) {
        pw::Framebuffer fb{storage.pixels};
        (void)fb.resize(s.vw, s.vh);
        const auto c = pw::FrameCtx::make(fb.width(), fb.height(), s.t, s.jt, s.steer, s.thr);
#if defined(__cpp_impl_reflection)
        CHECK(audit_finite_floats(c) == 17);
#endif
        pw::layers::render_journey(c, fb);
        check_hash(s.name, fb, s.expected);
    }
}

void test_full_engine_simulation() {
    // 150-tick interactive simulation
    {
        pw::OwnedEngine eng{};
        CHECK(eng->resize(1920, 1080) == ((320u << 16u) | 180u));

        int rendered = 0;
        eng->on_key(1, 1);
        eng->on_key(2, 1);
        for (int i = 0; i < 60; ++i) rendered += eng->tick(0.016f);
        eng->on_key(1, 0);
        eng->on_key(2, 0);

        eng->on_ptr(0, 7, 500.0f, 400.0f, 1920.0f, 1080.0f);
        eng->on_ptr(1, 7, 300.0f, 520.0f, 1920.0f, 1080.0f);
        for (int i = 0; i < 60; ++i) rendered += eng->tick(0.016f);
        eng->on_ptr(2, 7, 0.0f, 0.0f, 0.0f, 0.0f);

        for (int i = 0; i < 30; ++i) rendered += eng->tick(0.008f);

        CHECK(rendered == 135);
        check_hash("150-tick-sim", eng->fb(), 0xB407'148E'08E4'6F43ULL);
#if defined(__cpp_impl_reflection)
        CHECK(audit_finite_floats(eng->sim()) == 11);
#endif
    }

    // Engine valid from birth without prior resize() (no ensure_dims() needed)
    {
        pw::OwnedEngine eng{};
        CHECK(eng->tick(0.05f) == 1);
        CHECK(eng->fb().width() == 320 && eng->fb().height() == 180);
        check_hash("default-unresized-tick", eng->fb(), 0xACD2'8F81'4DFF'2194ULL);
    }
}

void test_cpp26_introspection() {
#if defined(__cpp_impl_reflection)
    constexpr std::size_t n_biomes = count_enumerators<pw::layers::BiomeKind>();
    constexpr std::size_t n_zones = count_enumerators<pw::layers::DistrictZone>();
    constexpr std::size_t n_arch = count_enumerators<pw::layers::Archetype>();
    constexpr std::size_t n_facades = count_enumerators<pw::layers::FacadeStyle>();
    static_assert(n_biomes == 3u && n_zones == 3u && n_arch == 5u && n_facades == 4u);
    std::printf(
        "  [C++26 Reflection P2996] Verified 4 domain enums (%zu/%zu/%zu/%zu) + SimState/FrameCtx finite floats OK\n",
        n_biomes, n_zones, n_arch, n_facades
    );
#else
    std::printf("  [Info] Compiled without -freflection (enable on GCC 16 with -std=c++26 -freflection)\n");
#endif

#if defined(__cpp_contracts) && __cpp_contracts >= 202502L
    std::printf("  [C++26 Contracts P2900] Active (__cpp_contracts = %ldL)\n", __cpp_contracts);
#else
    std::printf("  [Info] Compiled without -fcontracts (enable on GCC 16 with -std=c++26 -fcontracts)\n");
#endif

#if defined(__cpp_deleted_function) && __cpp_deleted_function >= 202403L
    std::printf("  [C++26 Deleted-with-Reason P2573R2] Active (__cpp_deleted_function = %ldL)\n",
                __cpp_deleted_function);
#endif

#if defined(__cpp_lib_saturation_arithmetic)
#  if __cpp_lib_saturation_arithmetic >= 202603L || (defined(_GLIBCXX_RELEASE) && _GLIBCXX_RELEASE >= 16)
    std::printf("  [C++26 Saturation Arithmetic P4052R0] Cross-checked clamp255 vs std::saturating_cast (%ldL) OK\n",
                __cpp_lib_saturation_arithmetic);
#  else
    std::printf("  [C++26 Saturation Arithmetic] Cross-checked clamp255 vs std::saturate_cast (%ldL) OK\n",
                __cpp_lib_saturation_arithmetic);
#  endif
#endif
}

} // namespace

int main() {
    test_math_and_color();
    test_framebuffer();
    test_input_and_scene();
    test_coast_11_layers();
    test_alpine_10_layers();
    test_12_golden_frames();
    test_full_engine_simulation();
    test_cpp26_introspection();

    if (g_failures != 0) {
        std::fprintf(stderr, "FAILED: %d check(s)\n", g_failures);
        return 1;
    }
    std::printf("ALL GOLDEN & UNIT TESTS PASSED (21 layer checkpoints + 12 golden frames + 150-tick sim = 100%% BIT-EXACT)!\n");
    return 0;
}
