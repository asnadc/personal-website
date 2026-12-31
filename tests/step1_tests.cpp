#include "../src/color.hpp"
#include "../src/config.hpp"
#include "../src/fb.hpp"
#include "../src/input.hpp"
#include "../src/math.hpp"
#include "../src/scene.hpp"

#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>

#if defined(__cpp_impl_reflection) && __cpp_impl_reflection >= 202506L
#include <meta>
#include <string_view>
#endif

namespace {

int g_failures = 0;

void fail(const char* file, int line, const char* expr) {
    std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expr);
    ++g_failures;
}

#define CHECK(...)                               \
    do {                                         \
        if (!(__VA_ARGS__)) {                    \
            fail(__FILE__, __LINE__, #__VA_ARGS__); \
        }                                        \
    } while (0)

[[nodiscard]] constexpr uint32_t fbits(float x) noexcept {
    return pw::bit_cast<uint32_t>(x);
}

// ============================================================================
// 1. Compile-time proofs (constexpr evaluation verified before main() runs)
// ============================================================================

static_assert(fbits(pw::fast_sin(0.0f)) == 0x0000'0000u);
static_assert(fbits(pw::fast_sin(0.5f)) == 0x3ef5'6a9au);
static_assert(fbits(pw::fast_sin(1.5707963267948966f)) == 0x3f7f'fffeu);
static_assert(fbits(pw::fast_sin(3.1415926535897932f)) == 0x34c6'6668u);
static_assert(fbits(pw::fast_sin(-2.3f)) == 0xbf3f'17b5u);
static_assert(fbits(pw::fast_sin(100.0f)) == 0xbf01'a343u);
static_assert(fbits(pw::fast_sin(-1000.5f)) == 0xbf7e'cc43u);

static_assert(fbits(pw::sqrt_f(-1.0f)) == 0x0000'0000u);
static_assert(fbits(pw::sqrt_f(0.0f)) == 0x0000'0000u);
static_assert(fbits(pw::sqrt_f(0.25f)) == 0x3f00'0000u);
static_assert(fbits(pw::sqrt_f(1.0f)) == 0x3f80'0000u);
static_assert(fbits(pw::sqrt_f(2.0f)) == 0x3fb5'04f3u);
static_assert(fbits(pw::sqrt_f(57'600.0f)) == 0x4370'0000u);
static_assert(fbits(pw::sqrt_f(12'345.678f)) == 0x42de'38e3u);

static_assert(pw::hash_u32(0x0000'0000u) == 0x0000'0000u);
static_assert(pw::hash_u32(0x0000'0001u) == 0x6889'90c0u);
static_assert(pw::hash_u32(0x0000'002au) == 0x1727'33c2u);
static_assert(pw::hash_u32(0xdead'beefu) == 0xe628'c683u);
static_assert(pw::hash_u32(0xffff'ffffu) == 0x6768'824au);

static_assert(pw::Abgr::from_rgb(0x12, 0x34, 0x56).raw == 0xFF56'3412u);
static_assert(pw::Abgr::from_rgb(-50, 300, 128).raw == 0xFF80'FF00u);
static_assert(pw::apply_scan(-10, 7) == 0);
static_assert(pw::apply_scan(255, 8) == 255);
static_assert(pw::apply_scan(255, 7) == ((255 * 7) >> 3));

// Compile-time FrameCtx bit-exact oracle proof (Valley).
constexpr pw::FrameCtx kValleyCtx = pw::FrameCtx::make(320, 180, 8.0f, 8.0f, 0.0f, 0.0f);
static_assert(kValleyCtx.horizon == 104);
static_assert(fbits(kValleyCtx.ground_h) == 0x4298'0000u);
static_assert(fbits(kValleyCtx.curve) == 0x3fb8'f0fcu);
static_assert(fbits(kValleyCtx.curve_drift) == 0x3fed'0123u);
static_assert(fbits(kValleyCtx.sun_x) == 0x4362'bdf5u);
static_assert(kValleyCtx.fog == pw::Rgb{8, 46, 76});

// ============================================================================
// 2. Runtime unit tests (100% parity with Rust/C99 + regression fixes)
// ============================================================================

void test_math() {
    CHECK(fbits(pw::sqrt_f(std::numeric_limits<float>::quiet_NaN())) == 0x0000'0000u);
    CHECK(pw::is_nan_f(std::numeric_limits<float>::quiet_NaN()));
    CHECK(!pw::is_finite_f(std::numeric_limits<float>::quiet_NaN()));
    CHECK(!pw::is_finite_f(std::numeric_limits<float>::infinity()));
    CHECK(!pw::is_finite_f(-std::numeric_limits<float>::infinity()));
    CHECK(pw::is_finite_f(0.0f));
    CHECK(pw::is_finite_f(-42.5f));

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
}

void test_color() {
    const pw::Abgr base = pw::Abgr::from_rgb(100, 200, 50);
    CHECK(base.blend_add(200, 100, -80) == pw::Abgr::from_rgb(255, 255, 0));
    CHECK(base.blend_alpha(200, 100, 150, 0.5f) == pw::Abgr::from_rgb(150, 150, 100));
    CHECK(pw::BAYER[0][0] == -8 && pw::BAYER[3][3] == -3);
}

void test_framebuffer() {
    auto storage = std::make_unique<pw::FramebufferStorage>();

    struct Case { int vw, vh, exp_w, exp_h; };
    constexpr Case cases[] = {
        {1920, 1080, 320, 180},
        {2560, 1080, 320, 180},
        {800, 800, 240, 240},
        {390, 844, 162, 352},
        {200, 1000, 84, 420},
        {1, 1, 240, 240},
        {0, -5, 240, 240},
        // Regression test: previously triggered float-cast-overflow UB in C99 demo.c;
        // matches WebAssembly -mnontrapping-fptoint & Rust saturating semantics.
        {1, std::numeric_limits<int>::max(), 64, 420},
        {std::numeric_limits<int>::max(), 1, 320, 180},
    };
    for (const auto& tc : cases) {
        pw::Framebuffer fb{storage->pixels};
        const auto [packed, _] = fb.resize(tc.vw, tc.vh);
        CHECK((packed >> 16) == static_cast<uint32_t>(tc.exp_w));
        CHECK((packed & 0xFFFFu) == static_cast<uint32_t>(tc.exp_h));
        CHECK(fb.width() == tc.exp_w);
        CHECK(fb.height() == tc.exp_h);
    }

    // Hysteresis test matching C99/Rust oracle.
    {
        pw::Framebuffer fb{storage->pixels};
        const auto r1 = fb.resize(390, 844);
        CHECK((r1.packed_dims >> 16) == 162u && (r1.packed_dims & 0xFFFFu) == 352u && r1.changed);

        const auto r2 = fb.resize(390, 820);
        CHECK((r2.packed_dims >> 16) == 162u && (r2.packed_dims & 0xFFFFu) == 352u && !r2.changed);

        const auto r3 = fb.resize(390, 600);
        CHECK((r3.packed_dims >> 16) == 192u && (r3.packed_dims & 0xFFFFu) == 296u && r3.changed);
    }

    // Drawing primitives, clipping, scanline attenuation & 2D operator[y, x].
    {
        pw::Framebuffer fb{storage->pixels};
        fb.clear();

        fb.put_px(-1, 0, 255, 255, 255);
        fb.put_px(pw::BASE_W, 0, 255, 255, 255);
        fb.blend_add(0, -1, 10, 10, 10);
        fb.blend_alpha(0, pw::BASE_H, 10, 10, 10, 0.5f);

        fb.put_px(2, 0, 160, 80, 40);
        fb.put_px(2, 1, 160, 80, 40);
        CHECK(fb[0, 2] == pw::Abgr::from_rgb(160, 80, 40).raw);
        CHECK(fb[1, 2] == pw::Abgr::from_rgb(140, 70, 35).raw);

        fb.draw_hline(4, -3, 0, 80, 40, 20);
        const uint32_t expected = pw::Abgr::from_rgb(80, 40, 20).raw;
        CHECK(fb[0, 0] == expected);
        CHECK(fb[0, 4] == expected);
        CHECK(fb[0, 5] == 0u);

        fb.blend_add(0, 0, 20, 10, 5);
        CHECK(fb[0, 0] == pw::Abgr::from_rgb(100, 50, 25).raw);
        fb.blend_alpha(0, 0, 200, 150, 125, 0.5f);
        CHECK(fb[0, 0] == pw::Abgr::from_rgb(150, 100, 75).raw);
    }
}

void test_input() {
    // 150-tick bit-exact simulation oracle.
    {
        pw::SimState sim{};
        int rendered = 0;

        sim.on_key(1, 1);
        sim.on_key(2, 1);
        for (int i = 0; i < 60; ++i) {
            if (sim.advance(0.016f)) ++rendered;
        }
        sim.on_key(1, 0);
        sim.on_key(2, 0);

        sim.on_ptr(0, 7, 500.0f, 400.0f, 1920.0f, 1080.0f);
        sim.on_ptr(1, 7, 300.0f, 520.0f, 1920.0f, 1080.0f);
        for (int i = 0; i < 60; ++i) {
            if (sim.advance(0.016f)) ++rendered;
        }
        sim.on_ptr(2, 7, 0.0f, 0.0f, 0.0f, 0.0f);

        for (int i = 0; i < 30; ++i) {
            if (sim.advance(0.008f)) ++rendered;
        }

        CHECK(rendered == 135);
        CHECK(fbits(sim.elapsed) == 0x400a'3d77u);
        CHECK(fbits(sim.journey_t) == 0x4055'36a6u);
        CHECK(fbits(sim.steer) == 0x3e6b'9f6cu);
        CHECK(fbits(sim.throttle) == 0x3eab'5680u);
    }

    // Edge cases, pacing & regression test for +/-INFINITY pointer poisoning.
    {
        pw::SimState sim{};
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();

        sim.on_ptr(0, 1, nan, 10.0f, 320.0f, 180.0f);
        CHECK(!sim.drag_active);

        // Regression: INFINITY previously passed (x == x) / (!x.is_nan()) and poisoned steer with NaN.
        sim.on_ptr(0, 1, inf, 10.0f, 320.0f, 180.0f);
        CHECK(!sim.drag_active);
        sim.on_ptr(1, 1, inf, 10.0f, 320.0f, 180.0f);
        CHECK(pw::is_finite_f(sim.target_steer));
        CHECK(pw::is_finite_f(sim.target_throttle));
        CHECK(sim.advance(0.016f));
        CHECK(pw::is_finite_f(sim.steer));
        CHECK(pw::is_finite_f(sim.throttle));

        // Vertical deadzone (+/-12 px).
        sim = pw::SimState{};
        sim.on_ptr(0, 1, 100.0f, 100.0f, 320.0f, 180.0f);
        sim.on_ptr(1, 1, 150.0f, 90.0f, 320.0f, 180.0f);
        CHECK(sim.target_steer > 0.0f);
        CHECK(sim.target_throttle == 0.0f);

        // Blur reset.
        sim.on_key(1, 1);
        sim.on_key(0, 0);
        CHECK(!sim.drag_active);
        CHECK(sim.target_steer == 0.0f);
        CHECK(sim.target_throttle == 0.0f);

        // Pacing: first tick renders even on NaN dt; second tick paces at 14ms.
        sim = pw::SimState{};
        CHECK(sim.advance(nan));
        CHECK(!sim.advance(0.008f));
        sim.mark_dirty();
        CHECK(sim.advance(0.001f));
    }
}

void test_scene() {
    for (int step = -5; step <= 100; ++step) {
        const float t = static_cast<float>(step) * 0.9f;
        const auto w = pw::BiomeWeights::at(t);
        const float sum = w.valley + w.coast + w.alpine;
        CHECK(pw::abs_f(sum - 1.0f) < 1e-6f);
        CHECK(w.valley >= 0.0f && w.coast >= 0.0f && w.alpine >= 0.0f);
    }
    CHECK(pw::BiomeWeights::at(-10.0f) == pw::BiomeWeights::at(0.0f));

    const auto trans = pw::FrameCtx::make(320, 180, 13.0f, 13.0f, 0.2f, 0.0f);
    CHECK(fbits(trans.weights.valley) == 0x3f00'0000u);
    CHECK(fbits(trans.weights.coast) == 0x3f00'0000u);
    CHECK(fbits(trans.curve) == 0x3eac'b28au);
    CHECK(fbits(trans.curve_drift) == 0x401d'd9bau);
    CHECK(fbits(trans.sun_x) == 0x435f'aafeu);
    CHECK(trans.fog == pw::Rgb{31, 40, 72});

    const auto portrait = pw::FrameCtx::make(162, 352, 20.0f, 20.0f, 0.3f, 0.4f);
    CHECK(portrait.horizon == 203);
    CHECK(fbits(portrait.ground_h) == 0x4315'0000u);
    CHECK(fbits(portrait.w_scale) == 0x3f01'999au);
    CHECK(fbits(portrait.sky_scale) == 0x3ff9'd89eu);
    CHECK(fbits(portrait.cam_scale) == 0x4077'd968u);
    CHECK(fbits(portrait.weights.coast) == 0x3f80'0000u);
    CHECK(fbits(portrait.curve) == 0xbf8a'8afau);
    CHECK(fbits(portrait.curve_drift) == 0x4004'f073u);
    CHECK(fbits(portrait.sun_x) == 0x42e4'6f2eu);
    CHECK(portrait.fog == pw::Rgb{54, 34, 68});
}

#if defined(__cpp_impl_reflection) && __cpp_impl_reflection >= 202506L
// C++26 Static Reflection (P2996R13 + P1306R5 template for):
// Automatically audits every float field (including nested BiomeWeights) for finiteness.
template <typename T>
int check_all_float_fields_finite(const T& obj, const char* type_name) {
    constexpr auto ctx = std::meta::access_context::current();
    int float_fields = 0;
    template for (constexpr auto mem : std::define_static_array(
                      std::meta::nonstatic_data_members_of(^^T, ctx))) {
        if constexpr (std::meta::type_of(mem) == ^^float) {
            ++float_fields;
            const float val = obj.[:mem:];
            if (!pw::is_finite_f(val)) {
                const auto name = std::meta::identifier_of(mem);
                std::fprintf(stderr, "REFLECTION FAIL: %s.%.*s is not finite\n",
                             type_name, static_cast<int>(name.size()), name.data());
                ++g_failures;
            }
        } else if constexpr (std::meta::type_of(mem) == ^^pw::BiomeWeights) {
            float_fields += check_all_float_fields_finite(obj.[:mem:], "BiomeWeights");
        }
    }
    return float_fields;
}

void test_cpp26_reflection() {
    pw::SimState sim{};
    sim.on_key(1, 1);
    (void)sim.advance(0.016f);
    const int sim_floats = check_all_float_fields_finite(sim, "SimState");
    CHECK(sim_floats == 11);

    const auto ctx = pw::FrameCtx::make(162, 352, 20.0f, 20.0f, 0.3f, 0.4f);
    const int ctx_floats = check_all_float_fields_finite(ctx, "FrameCtx");
    CHECK(ctx_floats == 17);

    std::printf("  [C++26 Reflection P2996] Audited %d SimState + %d FrameCtx float fields OK\n",
                sim_floats, ctx_floats);
}
#endif

} // namespace

int main() {
    test_math();
    test_color();
    test_framebuffer();
    test_input();
    test_scene();

#if defined(__cpp_impl_reflection) && __cpp_impl_reflection >= 202506L
    test_cpp26_reflection();
#else
    std::printf("  [Info] Compiled without -freflection (enable on GCC 16 with -std=c++26 -freflection)\n");
#endif

#if defined(__cpp_contracts) && __cpp_contracts >= 202502L
    std::printf("  [C++26 Contracts P2900] Active (__cpp_contracts = %ldL)\n",
                static_cast<long>(__cpp_contracts));
#else
    std::printf("  [Info] Compiled without -fcontracts (enable on GCC 16 with -std=c++26 -fcontracts)\n");
#endif

    if (g_failures != 0) {
        std::fprintf(stderr, "FAILED: %d check(s)\n", g_failures);
        return EXIT_FAILURE;
    }
    std::printf("ALL STEP 1 TESTS PASSED!\n");
    return EXIT_SUCCESS;
}
