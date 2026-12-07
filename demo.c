#include <stdint.h>
#include <stddef.h>

#define BASE_W 320
#define BASE_H 180
#define BASE_HORIZON 104
#define BASE_GROUND_H ((float)(BASE_H - BASE_HORIZON))
#define BASE_PIXELS (BASE_W * BASE_H)

#define MAX_W 320
#define MAX_H 420
#define MAX_PIXELS 65536

#define NUM_STARS 150
#define NUM_BLOCK_ROWS 15
#define NUM_BIRDS 7
#define NUM_SNOW 72
#define NUM_CLOUDS 8

#define CYCLE_LEN 45.0f
#define TRAVEL_SPEED 3.8f
#define BLOCK_SPACING 2.45f
#define DEPTH_BASE 26.0f
#define GROUND_X_SCALE 0.042f
#define BLOCK_X_SCALE (1.0f / (DEPTH_BASE * GROUND_X_SCALE))
#define MIN_FRAME_DT 0.014f

/* Freestanding memory primitives (kept by LTO only if LLVM emits calls) */
void *memcpy(void * restrict dst, const void * restrict src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memset(void *dst, int v, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    while (n--) *d++ = (uint8_t)v;
    return dst;
}

static uint32_t fb[MAX_PIXELS];
static int fb_w = BASE_W;
static int fb_h = BASE_H;
static int fb_ready = 0;

/* Persistent simulation and input state */
static float elapsed = 0.0f;
static float journey_t = 0.0f;
static float frame_accum = 0.0f;
static int has_rendered = 0;
static float steer = 0.0f;
static float target_steer = 0.0f;
static float throttle = 0.0f;
static float target_throttle = 0.0f;
static int key_left = 0;
static int key_right = 0;
static int key_up = 0;
static int key_down = 0;
static int drag_active = 0;
static int drag_id = 0;
static float drag_start_x = 0.0f;
static float drag_start_y = 0.0f;
static float drag_start_steer = 0.0f;
static float drag_start_throttle = 0.0f;

/* 4x4 Bayer matrix for subtle Amiga-style ordered dithering */
static const int8_t BAYER[4][4] = {
    { -8,  0, -6,  2 },
    {  4, -4,  6, -2 },
    { -5,  3, -7,  1 },
    {  7, -1,  5, -3 }
};

/* Per-frame shared state */
typedef struct {
    int w;
    int h;
    int horizon;
    float ground_h;
    float w_scale;
    float sky_scale;
    float cam_scale;
    float t;
    float journey_t;
    float steer;
    float throttle;
    float ship_enter;
    float world_vis;
    float birds_vis;
    float w_val;
    float w_coast;
    float w_alp;
    float curve;
    float curve_drift;
    float sun_x;
    int fog_r;
    int fog_g;
    int fog_b;
} FrameCtx;

/* Mountain ridge shading parameters */
typedef struct {
    float snow_lo, snow_hi, snow_mult;
    float snow_r, snow_g, snow_b;
    float val_r0, val_rk, cst_r0, cst_rk, alp_r0, alp_rk;
    float val_g0, val_gk, cst_g0, cst_gk, alp_g0, alp_gk;
    float val_b0, val_bk, cst_b0, cst_bk, alp_b0, alp_bk;
} RidgeStyle;

/* Frame-hoisted scene-blended ridge shading parameters */
typedef struct {
    float snow_lo, snow_hi, snow_mult;
    float snow_r, snow_g, snow_b;
    float r0, rk, g0, gk, b0, bk;
} RidgeColors;

/* Scene-specific architectural material palette */
typedef struct {
    float fr, fg, fb_c;     /* Front facade base */
    float sr, sg, sb_c;     /* Road-facing side facade */
    float rr, rg, rb;       /* Edge / roofline highlight */
    float wr, wg, wb;       /* Primary window / glass accent */
    float ar, ag, ab;       /* Secondary warm / beacon accent */
    int snow_cap;
} ArchPalette;

/* Precomputed urban slot per lateral tier (enables clean skybridge linking) */
typedef struct {
    int present;
    int sx;
    int hw;
    int bh;
    int archetype;
    float fog;
    uint32_t seed;
} TierSlot;

/* --- Freestanding math utilities (zero libm) --- */

static int floor_i(float x) {
    int i = (int)x;
    return (x < (float)i) ? (i - 1) : i;
}

static int round_i(float x) {
    return floor_i(x + 0.5f);
}

static inline float clamp_f(float x, float lo, float hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

static inline float lerp_f(float a, float b, float t) {
    return a + (b - a) * t;
}

static float wrap_f(float x, float period) {
    return x - period * (float)floor_i(x / period);
}

static float smoothstep(float edge0, float edge1, float x) {
    float u = clamp_f((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

static float sqrt_f(float x) {
    if (!(x > 0.0f)) return 0.0f;
    float g = (x > 1.0f) ? (x * 0.5f) : 1.0f;
    for (int i = 0; i < 16; i++) {
        g = 0.5f * (g + x / g);
    }
    return g;
}

static inline uint8_t clamp255(int v) {
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static uint32_t rgba(int r, int g, int b) {
    return (0xFFu << 24)
         | ((uint32_t)clamp255(b) << 16)
         | ((uint32_t)clamp255(g) << 8)
         | (uint32_t)clamp255(r);
}

static float fast_sin(float x) {
    const float TWO_PI = 6.28318530f;
    const float INV_TWO_PI = 0.159154943f;
    x -= TWO_PI * (float)((int)(x * INV_TWO_PI + (x >= 0.0f ? 0.5f : -0.5f)));
    float ax = x < 0.0f ? -x : x;
    float y = (1.27323954f * x) - (0.405284735f * x * ax);
    float ay = y < 0.0f ? -y : y;
    return 0.225f * (y * ay - y) + y;
}

static uint32_t hash_u32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static float hash_f(uint32_t seed) {
    return (float)(hash_u32(seed) & 0xFFFFu) / 65535.0f;
}

/* Smooth periodic scene weights summing to 1.0: Valley -> Coast -> Alpine */
static void get_scene_weights(float t, float *w_val, float *w_coast, float *w_alp) {
    if (t < 0.0f) t = 0.0f;
    float ct = wrap_f(t, CYCLE_LEN);

    float to_coast = smoothstep(11.0f, 15.0f, ct);
    float to_alp   = smoothstep(26.0f, 30.0f, ct);
    float to_val   = smoothstep(41.0f, 45.0f, ct);

    *w_coast = to_coast * (1.0f - to_alp);
    *w_alp   = to_alp * (1.0f - to_val);
    *w_val   = 1.0f - *w_coast - *w_alp;
}

static float scene_mix(const FrameCtx *c, float val, float coast, float alp) {
    return c->w_val * val + c->w_coast * coast + c->w_alp * alp;
}

static inline float road_center_x(const FrameCtx *c, float inv_y) {
    return (float)(c->w / 2) + c->curve * inv_y * inv_y * (56.0f * c->w_scale);
}

static inline float depth_fog(float depth) {
    return 1.0f / (1.0f + depth * depth * 0.015f);
}

/* --- Drawing primitives --- */

/* Scale channel by scanline factor without shifting negative integers (C99 6.5.7) */
static inline int apply_scan(int v, int scan) {
    return v <= 0 ? 0 : (v * scan) >> 3;
}

static void put_px(int x, int y, int r, int g, int b) {
    if (x < 0 || x >= fb_w || y < 0 || y >= fb_h) return;
    int scan = (y & 1) ? 7 : 8;
    fb[y * fb_w + x] = rgba(apply_scan(r, scan), apply_scan(g, scan), apply_scan(b, scan));
}

static void blend_add(int x, int y, int ar, int ag, int ab) {
    if (x < 0 || x >= fb_w || y < 0 || y >= fb_h) return;
    uint32_t p = fb[y * fb_w + x];
    int r = (int)(p & 0xFFu) + ar;
    int g = (int)((p >> 8) & 0xFFu) + ag;
    int b = (int)((p >> 16) & 0xFFu) + ab;
    fb[y * fb_w + x] = rgba(r, g, b);
}

static void blend_alpha(int x, int y, int sr, int sg, int sb, float a) {
    if (x < 0 || x >= fb_w || y < 0 || y >= fb_h || a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;
    uint32_t p = fb[y * fb_w + x];
    int dr = (int)(p & 0xFFu);
    int dg = (int)((p >> 8) & 0xFFu);
    int db = (int)((p >> 16) & 0xFFu);
    int r = (int)((float)dr + ((float)sr - (float)dr) * a);
    int g = (int)((float)dg + ((float)sg - (float)dg) * a);
    int b = (int)((float)db + ((float)sb - (float)db) * a);
    fb[y * fb_w + x] = rgba(r, g, b);
}

static void draw_hline(int x0, int x1, int y, int r, int g, int b) {
    if (y < 0 || y >= fb_h) return;
    if (x0 > x1) { int tmp = x0; x0 = x1; x1 = tmp; }
    if (x1 < 0 || x0 >= fb_w) return;
    if (x0 < 0) x0 = 0;
    if (x1 >= fb_w) x1 = fb_w - 1;
    int scan = (y & 1) ? 7 : 8;
    uint32_t col = rgba(apply_scan(r, scan), apply_scan(g, scan), apply_scan(b, scan));
    for (int x = x0; x <= x1; x++) fb[y * fb_w + x] = col;
}

/* --- Sky gradient + Amiga Copperbars --- */

static void draw_sky(const FrameCtx *c) {
    float sy = c->sky_scale;
    float bar_y[4];
    bar_y[0] = (34.0f + fast_sin(c->t * 0.95f) * 20.0f) * sy;
    bar_y[1] = (46.0f + fast_sin(c->t * 0.95f + 0.9f) * 22.0f) * sy;
    bar_y[2] = (58.0f + fast_sin(c->t * 0.95f + 1.8f) * 20.0f) * sy;
    bar_y[3] = (70.0f + fast_sin(c->t * 0.65f + 2.7f) * 16.0f) * sy;
    float half_h = 10.5f * sy;

    static const uint8_t bar_col[4][3] = {
        { 10,  75, 220 },
        {  0, 175, 255 },
        { 90, 235, 255 },
        { 35,  95, 200 }
    };

    float copper_strength = lerp_f(1.0f, scene_mix(c, 0.34f, 0.12f, 0.08f), c->world_vis);
    float hg_r = lerp_f(42.0f,  scene_mix(c, 54.0f,  165.0f, 48.0f),  c->world_vis);
    float hg_g = lerp_f(175.0f, scene_mix(c, 175.0f, 88.0f,  165.0f), c->world_vis);
    float hg_b = lerp_f(215.0f, scene_mix(c, 195.0f, 76.0f,  210.0f), c->world_vis);
    int hg_band = (int)(18.0f * sy);
    if (hg_band < 18) hg_band = 18;

    for (int y = 0; y <= c->horizon; y++) {
        float ny = (float)y / (float)c->horizon;
        float ny2 = ny * ny;

        float sky_r = scene_mix(c, 4.0f  + ny2 * 26.0f,  14.0f + ny2 * 96.0f, 2.0f  + ny2 * 14.0f);
        float sky_g = scene_mix(c, 14.0f + ny2 * 88.0f,  12.0f + ny2 * 48.0f, 10.0f + ny2 * 52.0f);
        float sky_b = scene_mix(c, 34.0f + ny  * 108.0f, 46.0f + ny  * 68.0f, 28.0f + ny  * 86.0f);

        int sr = (int)lerp_f(2.0f  + ny2 * 10.0f, sky_r, c->world_vis);
        int sg = (int)lerp_f(8.0f  + ny2 * 52.0f, sky_g, c->world_vis);
        int sb = (int)lerp_f(24.0f + ny  * 96.0f, sky_b, c->world_vis);

        int dist_h = c->horizon - y;
        if (dist_h < hg_band) {
            float hg = 1.0f - (float)dist_h / (float)hg_band;
            hg = hg * hg * hg;
            sr += (int)(hg * hg_r);
            sg += (int)(hg * hg_g);
            sb += (int)(hg * hg_b);
        }

        if (copper_strength > 0.02f) {
            for (int b = 0; b < 4; b++) {
                float dy = (float)y - bar_y[b];
                if (dy < 0.0f) dy = -dy;
                if (dy < half_h) {
                    float k = 1.0f - (dy / half_h);
                    float body = k * k * copper_strength;
                    float spec = body * k * k;
                    sr += (int)((float)bar_col[b][0] * body + 95.0f  * spec);
                    sg += (int)((float)bar_col[b][1] * body + 120.0f * spec);
                    sb += (int)((float)bar_col[b][2] * body + 130.0f * spec);
                }
            }
        }

        int scan = (y & 1) ? 7 : 8;
        const int8_t *bayer_row = BAYER[y & 3];
        uint32_t col[4];
        for (int k = 0; k < 4; k++) {
            int d = bayer_row[k];
            col[k] = rgba(apply_scan(sr + d, scan),
                          apply_scan(sg + d, scan),
                          apply_scan(sb + d, scan));
        }
        uint32_t *row = &fb[y * c->w];
        for (int x = 0; x < c->w; x++) {
            row[x] = col[x & 3];
        }
    }
}

/* --- 3D Starfield + occasional slow shooting stars --- */

static void draw_shooting_stars(const FrameCtx *c, float vis) {
    if (vis <= 0.05f) return;

    const float period = 7.5f;
    int idx = floor_i(c->t / period);
    float local_t = c->t - (float)idx * period;
    if (local_t > 0.85f) return;

    float u = local_t / 0.85f;
    float fade = fast_sin(u * 3.14159265f) * vis;
    if (fade <= 0.01f) return;

    uint32_t seed = (uint32_t)(idx + 11) * 19u;
    float x0 = (50.0f + hash_f(seed) * 210.0f) * c->w_scale;
    float y0 = (10.0f + hash_f(seed + 1u) * 26.0f) * c->sky_scale;
    float dir = (hash_u32(seed + 2u) & 1u) ? 1.0f : -1.0f;

    float head_x = x0 + dir * u * 54.0f * c->w_scale;
    float head_y = y0 + u * 22.0f * c->sky_scale;

    for (int s = 0; s < 14; s++) {
        float sf = 1.0f - (float)s / 14.0f;
        int px = (int)(head_x - dir * (float)s * 1.4f);
        int py = (int)(head_y - (float)s * 0.57f);
        if (py >= c->horizon - 8) continue;

        float k = sf * sf * fade;
        blend_add(px, py, (int)(160.0f * k), (int)(225.0f * k), (int)(255.0f * k));
    }
}

static void draw_stars(const FrameCtx *c) {
    float star_vis = lerp_f(1.0f, scene_mix(c, 0.55f, 0.18f, 0.85f), c->world_vis);
    float cx = (float)(c->w / 2);
    float cy = (float)c->horizon - 16.0f * c->sky_scale;
    float sx_k = 95.0f * c->w_scale;
    float sy_k = 65.0f * c->sky_scale;
    float boost = c->throttle > 0.0f ? c->throttle : 0.0f;
    float streak_step = 0.016f * (1.0f + boost * 0.85f);
    int streak_n = (boost > 0.25f) ? 4 : 3;

    for (int i = 0; i < NUM_STARS; i++) {
        uint32_t id = (uint32_t)(i + 1) * 3u;
        float sx0 = (hash_f(id) - 0.5f) * 2.4f;
        float sy0 = (hash_f(id + 1u) - 0.5f) * 1.4f;
        float z0  = hash_f(id + 2u);

        float speed = 0.20f + (float)(i & 3) * 0.05f;
        float pz = z0 - c->journey_t * speed;
        pz -= (float)floor_i(pz);
        pz += 0.03f;

        float bright = 1.03f - pz;
        bright = bright * bright * star_vis;

        for (int s = 0; s < streak_n; s++) {
            float tz = pz + (float)s * streak_step;
            int px = (int)(cx + (sx0 / tz) * sx_k);
            int py = (int)(cy + (sy0 / tz) * sy_k);
            if (py >= c->horizon) continue;

            float fade = (s == 0) ? 1.0f
                       : (s == 1 ? 0.48f : (s == 2 ? 0.22f : 0.12f * boost));
            blend_add(px, py,
                      (int)(150.0f * bright * fade),
                      (int)(215.0f * bright * fade),
                      (int)(245.0f * bright * fade));
        }
    }

    draw_shooting_stars(c, (c->w_val * 0.75f + c->w_alp * 1.0f) * c->world_vis);
}

/* --- Sky features: Aurora, Sunset disk, Stratified parallax clouds --- */

static void draw_aurora(const FrameCtx *c) {
    if (c->w_alp <= 0.01f) return;

    float sy = c->sky_scale;
    float band1_lo = 14.0f * sy;
    float band1_hi = 26.0f * sy;
    float band2_lo = 10.0f * sy;
    float band2_hi = 22.0f * sy;
    float inv_b1_lo = 1.0f / band1_lo;
    float inv_b1_hi = 1.0f / band1_hi;
    float inv_b2_lo = 1.0f / band2_lo;
    float inv_b2_hi = 1.0f / band2_hi;
    float alp_b2 = 55.0f * c->w_alp;
    int y_limit = c->horizon - 12;
    if (y_limit <= 6) return;

    for (int x = 0; x < c->w; x++) {
        float fx = (float)x * 0.025f;
        float wave1 = (fast_sin(fx * 1.4f + c->t * 0.38f) * 14.0f
                     + fast_sin(fx * 3.1f - c->t * 0.24f) * 6.0f) * sy;
        float wave2 = fast_sin(fx * 1.9f - c->t * 0.31f + 2.0f) * 11.0f * sy;

        float base_y1 = 30.0f * sy + wave1;
        float base_y2 = 46.0f * sy + wave2;
        float shimmer_alp = (0.65f + 0.35f * fast_sin(fx * 4.5f + c->t * 0.7f)) * c->w_alp;

        int y_min = floor_i((base_y1 - band1_lo < base_y2 - band2_lo)
                            ? (base_y1 - band1_lo) : (base_y2 - band2_lo));
        int y_max = floor_i((base_y1 + band1_hi > base_y2 + band2_hi)
                            ? (base_y1 + band1_hi) : (base_y2 + band2_hi)) + 1;
        if (y_min < 6) y_min = 6;
        if (y_max > y_limit) y_max = y_limit;

        uint32_t *dst = &fb[y_min * c->w + x];
        for (int y = y_min; y < y_max; y++, dst += c->w) {
            float d1 = (float)y - base_y1;
            float d2 = (float)y - base_y2;

            float a1 = (d1 > -band1_lo && d1 < band1_hi)
                ? (1.0f - (d1 < 0.0f ? -d1 * inv_b1_lo : d1 * inv_b1_hi)) : 0.0f;
            float a2 = (d2 > -band2_lo && d2 < band2_hi)
                ? (1.0f - (d2 < 0.0f ? -d2 * inv_b2_lo : d2 * inv_b2_hi)) : 0.0f;

            float intensity = (a1 * a1 * 0.75f + a2 * a2 * 0.55f) * shimmer_alp;
            if (intensity <= 0.02f) continue;

            uint32_t p = *dst;
            int r = (int)(p & 0xFFu) + (int)(18.0f * intensity);
            int g = (int)((p >> 8) & 0xFFu) + (int)(155.0f * intensity);
            int b = (int)((p >> 16) & 0xFFu) + (int)(135.0f * intensity + a2 * alp_b2);
            *dst = rgba(r, g, b);
        }
    }
}

static void draw_sunset_sun(const FrameCtx *c) {
    if (c->w_coast <= 0.01f) return;

    int sun_x = (int)c->sun_x;
    int rad = (int)(24.0f * lerp_f(0.82f, 1.0f, c->w_scale));
    if (rad < 10) rad = 10;
    int sun_y = c->horizon - (rad * 10) / 24;

    float r_f = (float)rad;
    float r2 = r_f * r_f;
    float inv_2r = 1.0f / (2.0f * r_f);
    int halo_rad = rad + 16;
    float halo_span = (float)(halo_rad * halo_rad) - r2;

    /* Wide low-sun atmospheric glare along the horizon */
    int glare_w = rad * 3;
    int glare_h = (int)(12.0f * c->sky_scale);
    if (glare_h < 8) glare_h = 8;
    for (int gy = 0; gy < glare_h; gy++) {
        int y = c->horizon - gy;
        if (y < 0) break;
        float vy = 1.0f - (float)gy / (float)glare_h;
        vy = vy * vy;
        for (int dx = -glare_w; dx <= glare_w; dx++) {
            int x = sun_x + dx;
            if (x < 0 || x >= c->w) continue;
            float vx = 1.0f - (float)(dx < 0 ? -dx : dx) / (float)glare_w;
            float g = vx * vx * vy * 0.28f * c->w_coast;
            if (g > 0.005f) {
                blend_add(x, y, (int)(210.0f * g), (int)(85.0f * g), (int)(65.0f * g));
            }
        }
    }

    int y_min = sun_y - halo_rad;
    if (y_min < 0) y_min = 0;

    for (int y = y_min; y <= c->horizon; y++) {
        int dy = y - sun_y;
        int dy2 = dy * dy;

        /* 3-stop solar gradient: incandescent cream -> vivid amber -> deep coral-magenta */
        float ny = clamp_f((float)(y - (sun_y - rad)) / (float)(rad * 2), 0.0f, 1.0f);
        float sr_f, sg_f, sb_f;
        if (ny < 0.5f) {
            float u = ny * 2.0f;
            sr_f = 255.0f;
            sg_f = lerp_f(246.0f, 162.0f, u);
            sb_f = lerp_f(188.0f, 68.0f,  u);
        } else {
            float u = (ny - 0.5f) * 2.0f;
            sr_f = lerp_f(255.0f, 226.0f, u);
            sg_f = lerp_f(162.0f, 52.0f,  u);
            sb_f = lerp_f(68.0f,  98.0f,  u);
        }

        /* Subtle retro horizontal scan-slices in the lower half of the disk */
        float slice_alpha = 1.0f;
        if (ny > 0.48f) {
            float low = (ny - 0.48f) / 0.52f;
            float phase = wrap_f(low * 5.0f - c->t * 0.18f, 1.0f);
            float gap = 0.08f + low * 0.22f;
            if (phase < gap) {
                float edge_s = smoothstep(0.0f, 0.04f, phase)
                             * (1.0f - smoothstep(gap - 0.04f, gap, phase));
                slice_alpha = 1.0f - edge_s * (0.55f + low * 0.30f);
            }
        }

        int sr = (int)sr_f;
        int sg = (int)sg_f;
        int sb = (int)sb_f;

        int x_min = sun_x - halo_rad;
        int x_max = sun_x + halo_rad;
        if (x_min < 0) x_min = 0;
        if (x_max >= c->w) x_max = c->w - 1;

        for (int x = x_min; x <= x_max; x++) {
            int dx = x - sun_x;
            int d2 = dx * dx + dy2;

            if (d2 <= (rad + 1) * (rad + 1)) {
                float aa = clamp_f((r2 - (float)d2) * inv_2r + 0.5f, 0.0f, 1.0f);
                if (aa > 0.0f) {
                    blend_alpha(x, y, sr, sg, sb, 0.96f * aa * slice_alpha * c->w_coast);
                }
                if (aa < 1.0f) {
                    float rim = (1.0f - aa) * 0.45f * c->w_coast;
                    blend_add(x, y, (int)(220.0f * rim), (int)(115.0f * rim), (int)(70.0f * rim));
                }
            } else if (d2 <= halo_rad * halo_rad) {
                float h = 1.0f - ((float)d2 - r2) / halo_span;
                float h2 = h * h;
                float halo = (h2 * h * 0.42f + h2 * 0.12f) * c->w_coast;
                blend_add(x, y,
                          (int)(225.0f * halo),
                          (int)(105.0f * halo),
                          (int)(68.0f * halo));
            }
        }
    }
}

static void draw_cloud_puff(const FrameCtx *c, int cx, int cy, int rx, int ry,
                            int tr, int tg, int tb,
                            int br, int bg, int bb, float alpha) {
    if (cx + rx < 0 || cx - rx >= c->w || cy + ry < 0 || cy - ry >= c->horizon) return;

    float inv_rx2 = 1.0f / (float)(rx * rx);
    float inv_ry2 = 1.0f / (float)(ry * ry);

    int dy_min = -ry;
    int dy_max = ry;
    if (cy + dy_min < 0) dy_min = -cy;
    if (cy + dy_max >= c->horizon - 2) dy_max = c->horizon - 3 - cy;

    int dx_min = -rx;
    int dx_max = rx;
    if (cx + dx_min < 0) dx_min = -cx;
    if (cx + dx_max >= c->w) dx_max = c->w - 1 - cx;

    for (int dy = dy_min; dy <= dy_max; dy++) {
        int y = cy + dy;
        float ny = (float)(dy + ry) / (float)(ry * 2 + 1);
        float dy2 = (float)(dy * dy) * inv_ry2;

        /* Vertical gradient: shadowed upper body -> horizon-lit underside */
        int cr = (int)lerp_f((float)tr, (float)br, ny * ny);
        int cg = (int)lerp_f((float)tg, (float)bg, ny * ny);
        int cb = (int)lerp_f((float)tb, (float)bb, ny * ny);

        for (int dx = dx_min; dx <= dx_max; dx++) {
            float d2 = (float)(dx * dx) * inv_rx2 + dy2;
            if (d2 >= 1.0f) continue;

            float a = alpha * clamp_f((1.0f - d2) * 1.65f, 0.0f, 1.0f);
            blend_alpha(cx + dx, y, cr, cg, cb, a);
        }
    }
}

static void draw_clouds(const FrameCtx *c) {
    if (c->world_vis <= 0.01f) return;

    /* Scene-blended cloud palette: top shadow & lit underside */
    int tr = (int)scene_mix(c, 14.0f, 58.0f, 22.0f);
    int tg = (int)scene_mix(c, 34.0f, 34.0f, 46.0f);
    int tb = (int)scene_mix(c, 68.0f, 74.0f, 76.0f);

    int br = (int)scene_mix(c, 36.0f,  215.0f, 70.0f);
    int bg = (int)scene_mix(c, 112.0f, 118.0f, 148.0f);
    int bb = (int)scene_mix(c, 156.0f, 110.0f, 182.0f);

    /* Keep clouds airy in Alpine pass so Aurora curtains stay prominent */
    float density = c->world_vis * scene_mix(c, 0.44f, 0.56f, 0.26f);
    float wrap_w = (float)(c->w + 140);

    for (int i = 0; i < NUM_CLOUDS; i++) {
        uint32_t id = (uint32_t)(i + 31) * 11u;
        int near_layer = (i >= NUM_CLOUDS / 2);

        float speed = near_layer ? 4.2f : 1.9f;
        float parallax = near_layer ? 11.0f : 5.0f;
        float start_x = hash_f(id) * wrap_w;
        int base_y = (int)((near_layer
            ? (44.0f + hash_f(id + 1u) * 28.0f)
            : (16.0f + hash_f(id + 1u) * 24.0f)) * c->sky_scale);

        float raw_x = start_x - c->t * speed - c->curve_drift * parallax;
        int cx = (int)wrap_f(raw_x, wrap_w) - 70;

        int rx = near_layer ? (20 + (int)(hash_f(id + 2u) * 14.0f)) : (15 + (int)(hash_f(id + 2u) * 10.0f));
        int ry = near_layer ? (5  + (int)(hash_f(id + 3u) * 3.0f))  : (3  + (int)(hash_f(id + 3u) * 2.0f));
        float a = density * (near_layer ? 1.0f : 0.72f);

        /* Three overlapping puffs form a stratified Amiga cloud bank */
        draw_cloud_puff(c, cx - rx / 2, base_y + 1, (rx * 3) / 4, (ry * 4) / 5, tr, tg, tb, br, bg, bb, a * 0.85f);
        draw_cloud_puff(c, cx + rx / 2, base_y + 1, (rx * 2) / 3, (ry * 4) / 5, tr, tg, tb, br, bg, bb, a * 0.85f);
        draw_cloud_puff(c, cx,          base_y - 1, rx,           ry,           tr, tg, tb, br, bg, bb, a);
    }
}

/* --- Parallax mountain silhouettes (scene-aware with snowcaps) --- */

static void prepare_ridge_colors(const FrameCtx *c, const RidgeStyle *st, RidgeColors *out) {
    out->snow_lo   = st->snow_lo;
    out->snow_hi   = st->snow_hi;
    out->snow_mult = st->snow_mult;
    out->snow_r    = st->snow_r;
    out->snow_g    = st->snow_g;
    out->snow_b    = st->snow_b;
    out->r0 = scene_mix(c, st->val_r0, st->cst_r0, st->alp_r0);
    out->rk = scene_mix(c, st->val_rk, st->cst_rk, st->alp_rk);
    out->g0 = scene_mix(c, st->val_g0, st->cst_g0, st->alp_g0);
    out->gk = scene_mix(c, st->val_gk, st->cst_gk, st->alp_gk);
    out->b0 = scene_mix(c, st->val_b0, st->cst_b0, st->alp_b0);
    out->bk = scene_mix(c, st->val_bk, st->cst_bk, st->alp_bk);
}

static void draw_mountain_span(const FrameCtx *c, int x, int top_y, int y_end,
                               float denom, const RidgeColors *rc) {
    int y_start = top_y < 0 ? 0 : top_y;
    if (y_end >= c->h) y_end = c->h - 1;
    if (y_start > y_end) return;

    float inv_denom = 1.0f / denom;
    float snow_k = c->w_alp * rc->snow_mult;
    int has_snow = (snow_k > 0.005f);
    uint32_t *dst = &fb[y_start * c->w + x];

    for (int y = y_start; y <= y_end; y++, dst += c->w) {
        float k = (float)(y - top_y) * inv_denom;
        float r = rc->r0 + k * rc->rk;
        float g = rc->g0 + k * rc->gk;
        float b = rc->b0 + k * rc->bk;

        if (has_snow) {
            float snow = snow_k * (1.0f - smoothstep(rc->snow_lo, rc->snow_hi, k));
            r = lerp_f(r, rc->snow_r, snow);
            g = lerp_f(g, rc->snow_g, snow);
            b = lerp_f(b, rc->snow_b, snow);
        }

        int scan = (y & 1) ? 7 : 8;
        *dst = rgba(apply_scan((int)r, scan),
                    apply_scan((int)g, scan),
                    apply_scan((int)b, scan));
    }
}

static void draw_mountains(const FrameCtx *c) {
    if (c->world_vis <= 0.001f) return;

    static const RidgeStyle FAR_RIDGE = {
        0.18f, 0.45f, 1.0f, 175.0f, 215.0f, 235.0f,
        4.0f,  6.0f,  24.0f, 16.0f, 16.0f, 14.0f,
        26.0f, 24.0f, 18.0f, 14.0f, 34.0f, 24.0f,
        54.0f, 36.0f, 46.0f, 24.0f, 64.0f, 34.0f
    };
    static const RidgeStyle NEAR_RIDGE = {
        0.12f, 0.32f, 0.8f, 150.0f, 198.0f, 224.0f,
        3.0f,  4.0f,  16.0f, 10.0f, 10.0f, 10.0f,
        18.0f, 14.0f, 12.0f, 10.0f, 24.0f, 18.0f,
        34.0f, 22.0f, 30.0f, 16.0f, 46.0f, 24.0f
    };

    RidgeColors far_col, near_col;
    prepare_ridge_colors(c, &FAR_RIDGE, &far_col);
    prepare_ridge_colors(c, &NEAR_RIDGE, &near_col);

    float alp_far_boost  = 1.0f + c->w_alp * 0.55f;
    float alp_near_boost = 1.0f + c->w_alp * 0.35f;
    float m_h_scale      = lerp_f(1.0f, c->sky_scale, 0.35f);
    float coast_lo       = (float)c->w * 0.34375f;
    float coast_hi       = (float)c->w * 0.625f;

    for (int x = 0; x < c->w; x++) {
        float coast_mask = 1.0f - c->w_coast * smoothstep(coast_lo, coast_hi, (float)x);
        float m_scale = c->world_vis * coast_mask * m_h_scale;
        if (m_scale <= 0.02f) continue;

        float fx = (float)x * 0.022f + c->curve_drift * 0.45f;
        float h_far = (9.0f
                    + fast_sin(fx * 1.1f) * 6.0f
                    + fast_sin(fx * 2.7f + 1.3f) * 3.5f
                    + fast_sin(fx * 5.3f + 0.4f) * 1.5f) * alp_far_boost;
        if (h_far < 2.0f) h_far = 2.0f;
        int top_far = c->horizon - (int)(h_far * m_scale);

        float nx = (float)x * 0.036f + c->curve_drift * 0.95f + 2.1f;
        float h_near = (5.5f
                     + fast_sin(nx * 1.3f) * 4.2f
                     + fast_sin(nx * 3.1f + 2.0f) * 2.2f) * alp_near_boost;
        if (h_near < 1.5f) h_near = 1.5f;
        int top_near = c->horizon - (int)(h_near * m_scale);

        /* Draw only the visible upper portion of the far ridge (no overdraw) */
        int far_end = (top_near - 1 < c->horizon) ? (top_near - 1) : c->horizon;
        draw_mountain_span(c, x, top_far,  far_end,    h_far  * m_scale + 1.0f, &far_col);
        draw_mountain_span(c, x, top_near, c->horizon, h_near * m_scale + 1.0f, &near_col);
    }
}

/* --- Flying birds in the upper sky (organic splitting/merging flocks & lighting-aware underside) --- */

static void draw_birds(const FrameCtx *c) {
    float birds_vis = c->birds_vis * (1.0f - c->w_alp * 0.85f);
    if (birds_vis <= 0.01f) return;

    /* Scene-blended backlit silhouette and horizon-lit underside base colors */
    float base_body_r = scene_mix(c, 10.0f, 26.0f, 12.0f);
    float base_body_g = scene_mix(c, 26.0f, 14.0f, 30.0f);
    float base_body_b = scene_mix(c, 48.0f, 34.0f, 52.0f);

    float base_rim_r  = scene_mix(c, 74.0f,  250.0f, 96.0f);
    float base_rim_g  = scene_mix(c, 202.0f, 170.0f, 234.0f);
    float base_rim_b  = scene_mix(c, 244.0f, 96.0f,  216.0f);

    /* Foreground dynamic flock (5 birds, slots 0..4): incommensurate weaves create
       continuous splitting, overtaking, and regrouping (1..5 birds per cluster) */
    static const float FX1[5] = { 0.17f, 0.21f, 0.14f, 0.24f, 0.19f };
    static const float FX2[5] = { 0.31f, 0.27f, 0.35f, 0.19f, 0.29f };
    static const float AX1[5] = { 28.0f, 34.0f, 30.0f, 36.0f, 32.0f };
    static const float AX2[5] = { 14.0f, 12.0f, 16.0f, 11.0f, 15.0f };
    static const float PH[5]  = { 0.4f,  2.1f,  4.3f,  1.2f,  5.1f  };

    static const float BIRD_FLAP[NUM_BIRDS]  = { 4.0f, 4.6f, 5.0f, 4.3f, 5.3f, 5.8f, 6.4f };
    static const float BIRD_GLIDE[NUM_BIRDS] = { 0.56f, 0.72f, 0.64f, 0.81f, 0.69f, 0.85f, 0.61f };

    float wrap_main = (float)(c->w + 160);
    float flock_x = wrap_f(48.0f + c->t * 14.0f - c->curve_drift * 10.0f, wrap_main) - 80.0f;
    float flock_y = 32.0f * c->sky_scale + fast_sin(c->t * 0.28f) * 6.0f * c->sky_scale;

    float wrap_far = (float)(c->w + 110);
    float sun_inv_w2 = 1.0f / ((58.0f * c->w_scale) * (58.0f * c->w_scale) + 1.0f);

    for (int i = 0; i < NUM_BIRDS; i++) {
        uint32_t id = (uint32_t)(i + 17) * 5u;
        int near_bird = (i < 5);
        float phase = hash_f(id + 3u) * 6.283185f;
        float bx, by;
        int span;
        float alpha;
        float effort = 0.0f; /* Forward/climb effort biases flap vs. glide */

        if (near_bird) {
            float t1 = c->t * FX1[i] + PH[i];
            float t2 = c->t * FX2[i] + PH[i] * 1.7f;
            float rel_x = fast_sin(t1) * AX1[i] + fast_sin(t2) * AX2[i];
            float rel_y = fast_sin(c->t * (0.31f + (float)i * 0.07f) + phase) * 9.5f
                        + fast_sin(c->t * 0.68f + PH[i]) * 3.5f;

            bx = wrap_f(flock_x + rel_x + 80.0f, wrap_main) - 80.0f;
            by = flock_y + rel_y * c->sky_scale;
            span = (i == 0) ? 5 : ((i <= 2) ? 4 : 3);
            alpha = (i == 0 ? 0.90f : (span >= 4 ? 0.82f : 0.72f)) * birds_vis;

            /* Derivative proxy: cos(x) = sin(x + pi/2); positive when surging forward */
            effort = fast_sin(t1 + 1.570796f) * 0.65f;
        } else {
            /* Distant high-altitude birds (2 slots): independent counter-drift & loose pair */
            int fi = i - 5;
            float speed = (fi == 0) ? -5.8f : 7.4f;
            float start_x = hash_f(id + 1u) * wrap_far;
            float base_y = (14.0f + hash_f(id + 2u) * 20.0f) * c->sky_scale;
            bx = wrap_f(start_x + c->t * speed - c->curve_drift * 4.0f, wrap_far) - 55.0f;
            by = base_y + fast_sin(c->t * 0.55f + phase) * 3.0f * c->sky_scale;
            span = (fi == 0) ? 2 : 3;
            alpha = (fi == 0 ? 0.48f : 0.58f) * birds_vis;
        }

        /* Flap-and-glide envelope biased by forward surge effort */
        float glide_env = fast_sin(c->t * BIRD_GLIDE[i] + phase * 1.3f) + effort * 0.45f;
        float flap_amp = 0.22f + 0.78f * smoothstep(-0.15f, 0.45f, glide_env);
        float flap_freq = BIRD_FLAP[i];

        /* Articulated wing: outer wingtip lags slightly behind the inner forearm */
        float beat_in  = fast_sin(c->t * flap_freq + phase) * flap_amp;
        float beat_out = fast_sin(c->t * flap_freq + phase - 0.65f) * flap_amp;

        int cx = round_i(bx);
        int cy = round_i(by - beat_in * (near_bird ? 0.65f : 0.35f));
        if (cx < -8 || cx >= c->w + 8 || cy < 2 || cy >= c->horizon - 3) continue;

        /* Spatial lighting modulation: horizon glow height + Sunset sun proximity */
        float horiz_k = clamp_f((float)cy / (float)c->horizon, 0.0f, 1.0f);
        float sun_prox = 0.0f;
        if (c->w_coast > 0.01f) {
            float sdx = bx - c->sun_x;
            sun_prox = (1.0f / (1.0f + sdx * sdx * sun_inv_w2)) * c->w_coast;
        }

        /* Darken silhouette slightly when backlit near the sun; warm/brighten underside bounce */
        float sil_k = 1.0f - sun_prox * 0.32f;
        int body_r = (int)(base_body_r * sil_k);
        int body_g = (int)(base_body_g * sil_k);
        int body_b = (int)(base_body_b * sil_k);

        int rim_r = (int)lerp_f(base_rim_r, 255.0f, sun_prox * 0.75f);
        int rim_g = (int)lerp_f(base_rim_g, 224.0f, sun_prox * 0.75f);
        int rim_b = (int)lerp_f(base_rim_b, 148.0f, sun_prox * 0.75f);

        /* Underside highlight reacts to horizon proximity, sun glow, and wing lift */
        float wing_open = 0.74f + 0.26f * clamp_f(0.5f - 0.5f * beat_in, 0.0f, 1.0f);
        float light_k = (0.48f + 0.52f * horiz_k + sun_prox * 0.42f) * wing_open;
        if (light_k > 1.25f) light_k = 1.25f;

        /* Compact bird body core + soft lit underbelly on larger birds */
        blend_alpha(cx, cy, body_r, body_g, body_b, alpha);
        if (span >= 4) {
            blend_alpha(cx + 1, cy, body_r, body_g, body_b, alpha);
            float belly_a = 0.28f * light_k * alpha;
            blend_alpha(cx,     cy + 1, rim_r, rim_g, rim_b, belly_a);
            blend_alpha(cx + 1, cy + 1, rim_r, rim_g, rim_b, belly_a * 0.85f);
        } else if (near_bird || sun_prox > 0.35f) {
            blend_alpha(cx, cy + 1, rim_r, rim_g, rim_b, 0.22f * light_k * alpha);
        }

        int prev_wy = 0;
        for (int w = 1; w <= span; w++) {
            float wf = (float)w / (float)span;
            /* Natural M-arch resting profile + elastic forearm/wingtip beat */
            float arch = -1.35f * (4.0f * wf * (1.0f - wf)) + 0.30f * wf * wf;
            float inner_k = wf * (1.0f - 0.40f * wf);
            float outer_k = wf * wf;
            float wy_f = arch + (beat_in * inner_k * 0.55f + beat_out * outer_k * 0.75f)
                              * (float)span * 0.52f;
            int wy = round_i(wy_f);
            if (cy + wy >= c->horizon - 2) continue;

            int lx = cx - w;
            int rx = (span >= 4) ? (cx + 1 + w) : (cx + w);

            /* Bridge vertical step > 1px so fast wingbeats never break into dots */
            if (wy - prev_wy > 1 || wy - prev_wy < -1) {
                int mid_y = cy + (prev_wy + wy) / 2;
                blend_alpha(lx, mid_y, body_r, body_g, body_b, alpha * 0.62f);
                blend_alpha(rx, mid_y, body_r, body_g, body_b, alpha * 0.62f);
            }
            prev_wy = wy;

            float tip_a = (w == span) ? (alpha * 0.85f) : alpha;
            blend_alpha(lx, cy + wy, body_r, body_g, body_b, tip_a);
            blend_alpha(rx, cy + wy, body_r, body_g, body_b, tip_a);

            /* Contiguous horizon/sun-lit underwing highlight (root -> mid-wing, no gap) */
            if (w <= 2 && (span >= 4 || (w == 1 && (near_bird || sun_prox > 0.25f)))) {
                float ra = (w == 1 ? 0.38f : 0.24f) * light_k * alpha;
                blend_alpha(lx, cy + wy + 1, rim_r, rim_g, rim_b, ra);
                blend_alpha(rx, cy + wy + 1, rim_r, rim_g, rim_b, ra);
            }
        }
    }
}

/* --- Curving perspective ground: cyber grid -> synchronized urban street grid --- */

static void draw_ground(const FrameCtx *c) {
    float sway = fast_sin(c->t * 0.4f) * 1.4f * (1.0f - c->world_vis);
    float travel = c->journey_t * TRAVEL_SPEED;

    /* Frame-invariant horizon glow palette */
    float hgr = scene_mix(c, 22.0f,  85.0f, 32.0f);
    float hgg = scene_mix(c, 95.0f,  46.0f, 95.0f);
    float hgb = scene_mix(c, 145.0f, 54.0f, 145.0f);

    /* Frame-invariant scene road/edge/dash tint multipliers */
    float edge_tint_r = scene_mix(c, 24.0f,  185.0f, 95.0f);
    float edge_tint_g = scene_mix(c, 155.0f, 115.0f, 215.0f);
    float edge_tint_b = scene_mix(c, 195.0f, 95.0f,  245.0f);

    float dash_tint_r = scene_mix(c, 18.0f,  140.0f, 70.0f);
    float dash_tint_g = scene_mix(c, 110.0f, 90.0f,  165.0f);
    float dash_tint_b = scene_mix(c, 150.0f, 80.0f,  200.0f);

    int blend_cyber = (c->world_vis < 1.0f);
    int has_coast   = (c->w_coast > 0.0f);
    float depth_k   = DEPTH_BASE * c->cam_scale;
    float hglow_k   = 0.20f * (BASE_GROUND_H / c->ground_h);
    float inv_gnd_h = 1.0f / c->ground_h;
    float inv_ws2   = 1.0f / (c->w_scale * c->w_scale);
    float rip_amp   = 7.0f * c->w_scale;
    float ocean_t   = c->t * 2.4f;

    for (int y = c->horizon + 1; y < c->h; y++) {
        float dy = (float)(y - c->horizon);
        float norm_y = dy * inv_gnd_h;
        float inv_y = 1.0f - norm_y;
        float depth = depth_k / dy;
        float fog = depth_fog(depth * c->w_scale);
        float hglow = 1.0f / (1.0f + dy * hglow_k);

        float road_cx = road_center_x(c, inv_y);

        float gz = depth + travel;
        int cz = floor_i(gz);
        float fz = gz - (float)cz;
        int z_line = (fz < 0.08f || fz > 0.92f);
        int band = (floor_i(gz * 0.65f) & 1);

        /* Cross-street coordinates synchronized with draw_urban_blocks() */
        float block_f = (gz - 0.55f) * (1.0f / BLOCK_SPACING);
        int block_row = floor_i(block_f);
        float block_frac = block_f - (float)block_row;
        int dist_mod = (block_row + 1) % 6;
        if (dist_mod < 0) dist_mod += 6;
        int is_cross_major = (dist_mod == 0) && (block_frac > 0.36f && block_frac < 0.72f);
        int is_cross_minor = !is_cross_major && ((block_row & 1) == 0)
                           && (block_frac > 0.45f && block_frac < 0.63f);
        int is_cross_road  = is_cross_major || is_cross_minor;
        int is_cross_mark  = is_cross_major && (block_frac > 0.52f && block_frac < 0.56f);

        /* Row-invariant highway & synchronized city surface palettes */
        float road_r = scene_mix(c, band ? 10.0f : 8.0f,  band ? 24.0f : 20.0f, band ? 26.0f : 22.0f);
        float road_g = scene_mix(c, band ? 24.0f : 20.0f, band ? 20.0f : 17.0f, band ? 42.0f : 36.0f);
        float road_b = scene_mix(c, band ? 44.0f : 38.0f, band ? 38.0f : 33.0f, band ? 64.0f : 56.0f);

        /* Urban street tarmac (Valley), coastal avenue (Coast), heated service track (Alpine) */
        float st_r = scene_mix(c, band ? 7.0f  : 5.0f,  band ? 20.0f : 17.0f, band ? 24.0f : 20.0f);
        float st_g = scene_mix(c, band ? 18.0f : 15.0f, band ? 16.0f : 13.0f, band ? 40.0f : 35.0f);
        float st_b = scene_mix(c, band ? 35.0f : 30.0f, band ? 32.0f : 28.0f, band ? 62.0f : 54.0f);

        /* Sidewalk / promenade curb bordering the highway */
        float sw_r = scene_mix(c, band ? 16.0f : 13.0f, band ? 44.0f : 38.0f, band ? 68.0f : 58.0f);
        float sw_g = scene_mix(c, band ? 36.0f : 30.0f, band ? 30.0f : 25.0f, band ? 98.0f : 86.0f);
        float sw_b = scene_mix(c, band ? 58.0f : 50.0f, band ? 48.0f : 42.0f, band ? 128.0f : 114.0f);

        /* Building lot / urban plaza slabs (subtle tonal contrast vs. streets) */
        float lot_r = scene_mix(c, band ? 11.0f : 9.0f,  band ? 36.0f : 30.0f, band ? 88.0f  : 76.0f);
        float lot_g = scene_mix(c, band ? 28.0f : 23.0f, band ? 26.0f : 21.0f, band ? 124.0f : 108.0f);
        float lot_b = scene_mix(c, band ? 46.0f : 40.0f, band ? 42.0f : 35.0f, band ? 156.0f : 140.0f);

        /* Row-invariant fog-scaled road and lane markings */
        float edge_r = edge_tint_r * fog;
        float edge_g = edge_tint_g * fog;
        float edge_b = edge_tint_b * fog;
        float dash_r = dash_tint_r * fog;
        float dash_g = dash_tint_g * fog;
        float dash_b = dash_tint_b * fog;
        float curb_r = dash_r * 0.25f;
        float curb_g = dash_g * 0.25f;
        float curb_b = dash_b * 0.25f;
        float lane_r = dash_r * 0.42f;
        float lane_g = dash_g * 0.42f;
        float lane_b = dash_b * 0.42f;
        float cyb_r  = 20.0f  * fog;
        float cyb_g  = 165.0f * fog;
        float cyb_b  = 225.0f * fog;

        float wave_row = has_coast ? fast_sin(depth * 2.4f - c->t * 2.2f) : 0.0f;
        float foam = 0.6f + 0.4f * wave_row;
        float foam_r = 65.0f + foam * 55.0f;
        float foam_g = 75.0f + foam * 65.0f;
        float foam_b = 95.0f + foam * 65.0f;
        float ocean_phase = depth * 2.1f - ocean_t;

        int hg_add_r = (int)(hglow * hgr);
        int hg_add_g = (int)(hglow * hgg);
        int hg_add_b = (int)(hglow * hgb);

        float sun_spec_k = (0.0022f + norm_y * 0.004f) * inv_ws2;
        float wx_step = depth * GROUND_X_SCALE;
        float wx = -road_cx * wx_step + sway;

        int scan = (y & 1) ? 7 : 8;
        const int8_t *bayer_row = BAYER[y & 3];
        int bayer_half[4];
        for (int k = 0; k < 4; k++) {
            bayer_half[k] = (((int)bayer_row[k] + 8) >> 1) - 4;
        }
        uint32_t *row = &fb[y * c->w];

        for (int x = 0; x < c->w; x++, wx += wx_step) {
            float awx = wx < 0.0f ? -wx : wx;
            float sr, sg, sb;

            if (awx < 1.15f) {
                sr = road_r;
                sg = road_g;
                sb = road_b;

                if (awx > 1.02f) {
                    sr += edge_r;
                    sg += edge_g;
                    sb += edge_b;
                } else if (awx < 0.055f && band) {
                    sr += dash_r;
                    sg += dash_g;
                    sb += dash_b;
                }
            } else {
                /* Land-side synchronized urban street grid (frontage, mid, outer avenues + cross-streets) */
                float lr, lg, lb;
                if (awx < 1.38f) {
                    /* Raised curb & pedestrian promenade */
                    lr = sw_r;
                    lg = sw_g;
                    lb = sw_b;
                    if (awx < 1.20f) {
                        lr += curb_r;
                        lg += curb_g;
                        lb += curb_b;
                    }
                } else {
                    int is_par_road = (awx < 1.60f)
                                   || (awx > 2.52f && awx < 2.82f)
                                   || (awx > 4.28f && awx < 4.62f);

                    if (is_par_road || is_cross_road) {
                        lr = st_r;
                        lg = st_g;
                        lb = st_b;

                        /* Subtle dashed lane guides along parallel avenues & major cross-avenues */
                        int par_dash = band && (
                            (awx > 2.64f && awx < 2.70f) ||
                            (awx > 4.42f && awx < 4.48f)
                        );
                        int cross_dash = is_cross_mark && !is_par_road && (((int)(awx * 3.0f) & 1) == 0);
                        if (par_dash || cross_dash) {
                            lr += lane_r;
                            lg += lane_g;
                            lb += lane_b;
                        }
                    } else {
                        /* Urban building lot / plaza pad */
                        lr = lot_r;
                        lg = lot_g;
                        lb = lot_b;
                    }
                }

                /* On Sunset Coast right side, blend smoothly into shoreline foam & shimmering ocean */
                if (has_coast && wx > 0.0f) {
                    float csr, csg, csb;
                    if (wx < 1.38f) {
                        csr = foam_r;
                        csg = foam_g;
                        csb = foam_b;
                    } else {
                        float rip = fast_sin(wx * 1.9f + ocean_phase);
                        float sun_dx = ((float)x - c->sun_x) + rip * rip_amp;
                        float sun_spec = 1.0f / (1.0f + sun_dx * sun_dx * sun_spec_k);
                        float sparkle = (rip > 0.35f) ? (rip - 0.35f) * 1.4f : 0.0f;
                        float rip_norm = rip * 0.5f + 0.5f;

                        csr = 10.0f + sun_spec * (165.0f + sparkle * 65.0f);
                        csg = 22.0f + sun_spec * (85.0f + sparkle * 50.0f) + rip_norm * 8.0f;
                        csb = 54.0f + sun_spec * 45.0f + rip_norm * 18.0f;
                    }
                    sr = lerp_f(lr, csr, c->w_coast);
                    sg = lerp_f(lg, csg, c->w_coast);
                    sb = lerp_f(lb, csb, c->w_coast);
                } else {
                    sr = lr;
                    sg = lg;
                    sb = lb;
                }
            }

            int br, bg, bb;
            if (blend_cyber) {
                int cx = floor_i(wx);
                float fx = wx - (float)cx;
                int x_line = (fx < 0.075f || fx > 0.925f);
                int checker = ((cx + cz) & 1);

                float cr = checker ? 3.0f  : 1.0f;
                float cg = checker ? 18.0f : 11.0f;
                float cb = checker ? 46.0f : 30.0f;
                if (x_line || z_line) {
                    cr += cyb_r;
                    cg += cyb_g;
                    cb += cyb_b;
                }
                br = (int)lerp_f(cr, sr, c->world_vis) + hg_add_r;
                bg = (int)lerp_f(cg, sg, c->world_vis) + hg_add_g;
                bb = (int)lerp_f(cb, sb, c->world_vis) + hg_add_b;
            } else {
                br = (int)sr + hg_add_r;
                bg = (int)sg + hg_add_g;
                bb = (int)sb + hg_add_b;
            }

            int d = bayer_half[x & 3];
            row[x] = rgba(apply_scan(br + d, scan),
                          apply_scan(bg + d, scan),
                          apply_scan(bb + d, scan));
        }
    }
}

/* --- Procedural multi-tier futuristic urbanism (kitbashed architecture) --- */

static void draw_contact_ao(int cx, int base_y, int half_w, float fog) {
    if (half_w < 1 || base_y < 0 || base_y >= fb_h) return;
    int x0 = cx - half_w - 1;
    int x1 = cx + half_w + 1;
    if (x1 < 0 || x0 >= fb_w) return;
    if (x0 < 0) x0 = 0;
    if (x1 >= fb_w) x1 = fb_w - 1;

    float a0 = 0.34f * fog;
    float a1 = 0.18f * fog;
    for (int x = x0; x <= x1; x++) {
        blend_alpha(x, base_y, 0, 4, 12, a0);
        if (base_y + 1 < fb_h) blend_alpha(x, base_y + 1, 0, 4, 12, a1);
    }
}

/* Taperable 2-face 3D prism with 4 building-local facade styles (zero shimmer) */
static void draw_prism(int cx, int base_y, int bot_hw, int top_hw, int height,
                       int side, float fog, int fog_r, int fog_g, int fog_b,
                       const ArchPalette *p, uint32_t seed,
                       int facade_style, int num_floors, int roof_slant) {
    if (height < 2) return;
    if (bot_hw < 1) bot_hw = 1;
    if (top_hw < 1) top_hw = 1;

    int max_hw = bot_hw > top_hw ? bot_hw : top_hw;
    int y0 = base_y - height;
    if (cx + max_hw < 0 || cx - max_hw >= fb_w || base_y < 0 || y0 >= fb_h) return;

    int f_r = (int)lerp_f((float)fog_r, p->fr, fog);
    int f_g = (int)lerp_f((float)fog_g, p->fg, fog);
    int f_b = (int)lerp_f((float)fog_b, p->fb_c, fog);

    int s_r = (int)lerp_f((float)fog_r, p->sr, fog);
    int s_g = (int)lerp_f((float)fog_g, p->sg, fog);
    int s_b = (int)lerp_f((float)fog_b, p->sb_c, fog);

    int r_r = (int)lerp_f((float)fog_r, p->rr, fog);
    int r_g = (int)lerp_f((float)fog_g, p->rg, fog);
    int r_b = (int)lerp_f((float)fog_b, p->rb, fog);

    int use_alt = ((seed >> 9) & 3u) == 0u;
    int w_r = (int)lerp_f((float)fog_r, use_alt ? p->ar : p->wr, fog);
    int w_g = (int)lerp_f((float)fog_g, use_alt ? p->ag : p->wg, fog);
    int w_b = (int)lerp_f((float)fog_b, use_alt ? p->ab : p->wb, fog);

    int sn_r = (int)lerp_f((float)fog_r, 188.0f, fog);
    int sn_g = (int)lerp_f((float)fog_g, 224.0f, fog);
    int sn_b = (int)lerp_f((float)fog_b, 244.0f, fog);

    int slant_h = (roof_slant != 0 && height >= 8 && top_hw >= 3) ? (height / 5) : 0;
    if (slant_h > 6) slant_h = 6;

    /* Calm vertical accent band on the road-facing side of select tall buildings */
    int has_side_band = (height >= 18 && max_hw >= 5 && ((seed >> 13) & 3u) == 0u);
    int sb_y0 = slant_h + height / 6;
    int sb_y1 = (height * 5) / 6;

    int y_start = y0 < 0 ? 0 : y0;
    int y_end   = base_y >= fb_h ? (fb_h - 1) : base_y;

    for (int y = y_start; y <= y_end; y++) {
        int dy = y - y0;
        int hw = top_hw + ((bot_hw - top_hw) * dy) / height;
        if (hw < 1) hw = 1;

        int x0 = cx - hw;
        int x1 = cx + hw;

        if (slant_h > 0 && dy < slant_h) {
            int trim = ((slant_h - dy) * hw) / (slant_h + 1);
            if (roof_slant > 0) x0 += trim;
            else x1 -= trim;
            if (x0 > x1) continue;
        }

        if (dy == 0) {
            if (p->snow_cap) draw_hline(x0, x1, y, sn_r, sn_g, sn_b);
            else draw_hline(x0, x1, y, r_r, r_g, r_b);
            continue;
        }

        int cur_w = x1 - x0;
        int side_w = (cur_w * 2) / 9;
        if (side_w < 1 && cur_w >= 4) side_w = 1;
        int split_x = (side < 0) ? (x1 - side_w) : (x0 + side_w);

        if (side < 0) {
            draw_hline(x0, split_x, y, f_r, f_g, f_b);
            if (split_x + 1 <= x1) draw_hline(split_x + 1, x1, y, s_r, s_g, s_b);
        } else {
            if (x0 <= split_x - 1) draw_hline(x0, split_x - 1, y, s_r, s_g, s_b);
            draw_hline(split_x, x1, y, f_r, f_g, f_b);
        }

        /* Slanted roofline highlight or snow cap along the angled edge */
        if (slant_h > 0 && dy < slant_h) {
            int ex = (roof_slant > 0) ? x0 : x1;
            if (p->snow_cap) put_px(ex, y, sn_r, sn_g, sn_b);
            else put_px(ex, y, r_r, r_g, r_b);
        }

        /* Vertical bevel highlight on the road-facing corner */
        if (cur_w >= 5) {
            put_px(split_x, y, r_r, r_g, r_b);
        }

        /* Vertical luminous trim inset on the road-facing side face */
        if (has_side_band && side_w >= 2 && dy >= sb_y0 && dy <= sb_y1) {
            int bx = (side < 0) ? (split_x + 1 + side_w / 2) : (split_x - 1 - side_w / 2);
            put_px(bx, y, w_r, w_g, w_b);
        }

        /* Style 1: Vertical luminous fins running cleanly along the facade */
        if (facade_style == 1 && cur_w >= 5 && dy >= slant_h + 2 && dy <= height - 2) {
            int fx0 = (side < 0) ? (x0 + 1) : (split_x + 1);
            int fx1 = (side < 0) ? (split_x - 1) : (x1 - 1);
            int fw = fx1 - fx0;
            if (fw >= 2) {
                put_px(fx0 + fw / 2, y, w_r, w_g, w_b);
                if (fw >= 8) {
                    put_px(fx0 + fw / 4, y, w_r, w_g, w_b);
                    put_px(fx0 + (fw * 3) / 4, y, w_r, w_g, w_b);
                }
            }
        }
    }

    /* Styles 0, 2, 3: Building-local horizontal floor details (locked to facade) */
    if (facade_style != 1 && num_floors > 1 && height >= 8 && max_hw >= 2) {
        int end_f = (facade_style == 3) ? 2 : num_floors;

        for (int f = 1; f < end_f; f++) {
            uint32_t fh = hash_u32(seed ^ (uint32_t)(f * 31));
            if (facade_style != 3 && (fh & 3u) == 0u) continue;

            int wy = y0 + (f * height) / num_floors;
            if (wy <= y0 + slant_h + 1 || wy >= base_y - 1) continue;

            int dy = wy - y0;
            int hw = top_hw + ((bot_hw - top_hw) * dy) / height;
            if (hw < 2) continue;

            int x0 = cx - hw;
            int x1 = cx + hw;
            int side_w = ((x1 - x0) * 2) / 9;
            if (side_w < 1 && (x1 - x0) >= 4) side_w = 1;
            int split_x = (side < 0) ? (x1 - side_w) : (x0 + side_w);

            int fx0 = (side < 0) ? (x0 + 2) : (split_x + 2);
            int fx1 = (side < 0) ? (split_x - 2) : (x1 - 2);
            int fw = fx1 - fx0 + 1;
            if (fw < 2) continue;

            if (facade_style == 0 || facade_style == 3) {
                /* Continuous architectural ribbon window or brutalist upper gallery */
                draw_hline(fx0, fx1, wy, w_r, w_g, w_b);
                if (fw >= 7 && facade_style == 0) {
                    put_px(fx0 + fw / 2, wy, f_r, f_g, f_b);
                }
            } else {
                /* Style 2: Asymmetric lit window cells in local facade coordinates */
                int cols = fw >= 10 ? 4 : (fw >= 5 ? 3 : 2);
                for (int col = 0; col < cols; col++) {
                    if (((fh >> (col + 2)) & 3u) == 0u) continue;
                    int wx0 = fx0 + (col * fw) / cols;
                    int wx1 = fx0 + ((col + 1) * fw) / cols - 2;
                    if (wx1 < wx0) wx1 = wx0;
                    draw_hline(wx0, wx1, wy, w_r, w_g, w_b);
                }
            }
        }
    }
}

/* Geodesic / observatory dome with directional shading and latitude accents */
static void draw_dome(int cx, int base_y, int rx, int ry, int side,
                      float fog, int fog_r, int fog_g, int fog_b,
                      const ArchPalette *p) {
    if (rx < 2 || ry < 2) return;
    if (cx + rx < 0 || cx - rx >= fb_w || base_y < 0 || base_y - ry >= fb_h) return;

    float inv_rx2 = 1.0f / (float)(rx * rx);
    float inv_ry2 = 1.0f / (float)(ry * ry);

    int dy_min = 0;
    int dy_max = ry;
    if (base_y - dy_max < 0) dy_max = base_y;
    if (base_y >= fb_h) dy_min = base_y - (fb_h - 1);

    int dx_min = -rx;
    int dx_max = rx;
    if (cx + dx_min < 0) dx_min = -cx;
    if (cx + dx_max >= fb_w) dx_max = fb_w - 1 - cx;

    for (int dy = dy_min; dy <= dy_max; dy++) {
        int y = base_y - dy;
        float ny = (float)dy / (float)ry;
        float dy2 = (float)(dy * dy) * inv_ry2;

        for (int dx = dx_min; dx <= dx_max; dx++) {
            float d2 = (float)(dx * dx) * inv_rx2 + dy2;
            if (d2 > 1.0f) continue;

            float nx = (float)dx / (float)rx;
            float lit = (side < 0) ? (nx * 0.45f + 0.50f) : (-nx * 0.45f + 0.50f);
            lit = clamp_f(lit + ny * 0.35f, 0.0f, 1.0f);

            float br = lerp_f(p->fr, p->rr, lit * 0.72f);
            float bg = lerp_f(p->fg, p->rg, lit * 0.72f);
            float bb = lerp_f(p->fb_c, p->rb, lit * 0.72f);

            /* Subtle luminous latitude ring near dome base */
            if (dy == 1 || (ry >= 7 && dy == ry / 2 && ((dx & 1) == 0))) {
                br = lerp_f(br, p->wr, 0.55f);
                bg = lerp_f(bg, p->wg, 0.55f);
                bb = lerp_f(bb, p->wb, 0.55f);
            } else if (p->snow_cap && ny > 0.72f) {
                br = lerp_f(br, 188.0f, 0.65f);
                bg = lerp_f(bg, 224.0f, 0.65f);
                bb = lerp_f(bb, 244.0f, 0.65f);
            }

            put_px(cx + dx, y,
                   (int)lerp_f((float)fog_r, br, fog),
                   (int)lerp_f((float)fog_g, bg, fog),
                   (int)lerp_f((float)fog_b, bb, fog));
        }
    }
}

/* Enclosed elevated skybridge connecting two same-row buildings */
static void draw_skybridge(int x_a, int x_b, int y_mid, int bridge_h,
                           float fog, int fog_r, int fog_g, int fog_b,
                           const ArchPalette *p) {
    if (x_a > x_b) { int tmp = x_a; x_a = x_b; x_b = tmp; }
    int span = x_b - x_a;
    if (span < 4 || bridge_h < 2) return;
    if (x_b < 0 || x_a >= fb_w) return;

    int y_top = y_mid - bridge_h / 2;
    int y_bot = y_top + bridge_h - 1;
    if (y_bot < 0 || y_top >= fb_h) return;

    int top_r = (int)lerp_f((float)fog_r, p->snow_cap ? 185.0f : p->rr, fog);
    int top_g = (int)lerp_f((float)fog_g, p->snow_cap ? 222.0f : p->rg, fog);
    int top_b = (int)lerp_f((float)fog_b, p->snow_cap ? 242.0f : p->rb, fog);

    int hull_r = (int)lerp_f((float)fog_r, p->fr * 0.85f, fog);
    int hull_g = (int)lerp_f((float)fog_g, p->fg * 0.85f, fog);
    int hull_b = (int)lerp_f((float)fog_b, p->fb_c * 0.85f, fog);

    int gls_r = (int)lerp_f((float)fog_r, lerp_f(p->sr, p->wr, 0.78f), fog);
    int gls_g = (int)lerp_f((float)fog_g, lerp_f(p->sg, p->wg, 0.78f), fog);
    int gls_b = (int)lerp_f((float)fog_b, lerp_f(p->sb_c, p->wb, 0.78f), fog);

    draw_hline(x_a, x_b, y_top, top_r, top_g, top_b);
    if (y_bot > y_top) {
        draw_hline(x_a, x_b, y_bot, hull_r, hull_g, hull_b);
    }

    /* Enclosed glass transit corridor with bridge-local structural ribs */
    int rib_count = span >= 20 ? 5 : (span >= 10 ? 3 : 2);
    for (int y = y_top + 1; y < y_bot; y++) {
        draw_hline(x_a, x_b, y, gls_r, gls_g, gls_b);
        for (int r = 1; r < rib_count; r++) {
            int rx = x_a + (r * span) / rib_count;
            put_px(rx, y, hull_r, hull_g, hull_b);
        }
    }

    /* Subtle drop shadow underneath the bridge deck */
    if (y_bot + 1 < fb_h) {
        int sx0 = x_a < 0 ? 0 : x_a;
        int sx1 = x_b >= fb_w ? (fb_w - 1) : x_b;
        float sa = 0.22f * fog;
        for (int x = sx0; x <= sx1; x++) {
            blend_alpha(x, y_bot + 1, 0, 4, 12, sa);
        }
    }
}

/* Rooftop tech crowns: spires, twin masts, or elevated helipad deck */
static void draw_crown(int cx, int top_y, int hw, int spire_h, float fog,
                       int fog_r, int fog_g, int fog_b,
                       const ArchPalette *p, uint32_t seed) {
    if (spire_h < 2) return;
    int mr = (int)lerp_f((float)fog_r, p->rr * 0.85f, fog);
    int mg = (int)lerp_f((float)fog_g, p->rg * 0.85f, fog);
    int mb = (int)lerp_f((float)fog_b, p->rb * 0.85f, fog);

    int kind = (int)((seed >> 11) & 3u);
    if (kind == 0 && hw >= 3) {
        /* Twin asymmetric relay masts */
        int span = hw / 2;
        for (int k = 0; k < 2; k++) {
            int sx = cx + (k == 0 ? -span : span);
            int sh = (k == 1) ? ((spire_h * 3) / 4) : spire_h;
            if (sh < 2) sh = 2;
            for (int my = 1; my <= sh; my++) put_px(sx, top_y - my, mr, mg, mb);
            blend_add(sx, top_y - sh - 1,
                      (int)(p->ar * 0.55f * fog),
                      (int)(p->ag * 0.55f * fog),
                      (int)(p->ab * 0.55f * fog));
        }
    } else if (kind == 1 && hw >= 3) {
        /* Elevated helipad / beacon deck with twin corner lights */
        int dw = hw > 6 ? 5 : (hw - 1);
        draw_hline(cx - dw, cx + dw, top_y - 1, mr, mg, mb);
        blend_add(cx - dw, top_y - 2,
                  (int)(p->wr * 0.50f * fog),
                  (int)(p->wg * 0.50f * fog),
                  (int)(p->wb * 0.50f * fog));
        blend_add(cx + dw, top_y - 2,
                  (int)(p->wr * 0.50f * fog),
                  (int)(p->wg * 0.50f * fog),
                  (int)(p->wb * 0.50f * fog));
    } else {
        /* Single slender comms spire with cross-bar and steady summit beacon */
        for (int my = 1; my <= spire_h; my++) put_px(cx, top_y - my, mr, mg, mb);
        if (spire_h >= 5) {
            int cy = top_y - (spire_h * 2) / 3;
            draw_hline(cx - 1, cx + 1, cy, mr, mg, mb);
        }
        blend_add(cx, top_y - spire_h - 1,
                  (int)(p->ar * 0.55f * fog),
                  (int)(p->ag * 0.55f * fog),
                  (int)(p->ab * 0.55f * fog));
    }
}

/* Assemble a multi-part building from precomputed slot geometry */
static void draw_kitbash_building(const TierSlot *sl, int sy, int side,
                                  int tier, int scene_id,
                                  int fog_r, int fog_g, int fog_b,
                                  const ArchPalette *pal) {
    int sx = sl->sx;
    int hw = sl->hw;
    int bh = sl->bh;
    float fog = sl->fog;
    uint32_t seed = sl->seed;
    uint32_t h0 = hash_u32(seed);
    int facade = (int)((h0 >> 2) & 3u);
    int archetype = sl->archetype;

    draw_contact_ao(sx, sy, hw, fog);

    if (archetype == 0) {
        /* Stepped skyscraper with setback crown and rooftop tech */
        int slant = ((h0 >> 8) & 3u) == 0u ? side : 0;
        int floors = tier == 0 ? 4 : (tier == 1 ? 7 : 10);
        draw_prism(sx, sy, hw, hw, bh, side, fog, fog_r, fog_g, fog_b,
                   pal, seed, facade, floors, slant);
        if (bh >= 10 && hw >= 3) {
            int ch = bh / 4;
            int cw = (hw * 3) / 5;
            draw_prism(sx, sy - bh, cw, cw, ch, side, fog, fog_r, fog_g, fog_b,
                       pal, seed + 5u, 3, 3, 0);
            if (tier >= 1 && ((h0 >> 10) & 1u)) {
                draw_crown(sx, sy - bh - ch, cw, ch / 2 + 2, fog, fog_r, fog_g, fog_b,
                           pal, seed);
            }
        }
    } else if (archetype == 1) {
        /* Tapered arcology / Alpine A-frame with narrow upper deck */
        int top_hw = (hw * (scene_id == 2 ? 45 : 60)) / 100;
        if (top_hw < 1) top_hw = 1;
        int floors = tier == 0 ? 4 : (tier == 1 ? 7 : 9);
        draw_prism(sx, sy, hw, top_hw, bh, side, fog, fog_r, fog_g, fog_b,
                   pal, seed, facade, floors, 0);
        if (bh >= 12 && top_hw >= 2) {
            int ch = bh / 6;
            draw_prism(sx, sy - bh, top_hw, top_hw, ch, side, fog, fog_r, fog_g, fog_b,
                       pal, seed + 6u, 3, 2, 0);
            draw_crown(sx, sy - bh - ch, top_hw, ch + 2, fog, fog_r, fog_g, fog_b,
                       pal, seed + 3u);
        }
    } else if (archetype == 2) {
        /* Cantilevered neo-brutalist tower (narrower shaft supporting wider upper mass) */
        int shaft_h = (bh * 3) / 5;
        int shaft_w = (hw * 2) / 3;
        if (shaft_w < 1) shaft_w = 1;
        draw_prism(sx, sy, shaft_w, shaft_w, shaft_h, side, fog, fog_r, fog_g, fog_b,
                   pal, seed, 1, 5, 0);
        int head_h = bh - shaft_h;
        int head_top = (hw * 9) / 10;
        if (head_top < shaft_w) head_top = shaft_w;
        draw_prism(sx, sy - shaft_h, shaft_w, head_top, head_h, side, fog, fog_r, fog_g, fog_b,
                   pal, seed + 7u, 0, 4, side);
        if (tier >= 1 && head_h >= 6) {
            draw_crown(sx, sy - bh, head_top, bh / 7 + 1, fog, fog_r, fog_g, fog_b,
                       pal, seed + 19u);
        }
    } else if (archetype == 3) {
        /* Terraced civic/coastal pavilion crowned with a geodesic dome */
        int pod_h = (bh * 3) / 5;
        if (pod_h < 3) pod_h = 3;
        draw_prism(sx, sy, hw, (hw * 9) / 10, pod_h, side, fog, fog_r, fog_g, fog_b,
                   pal, seed, 0, 4, 0);
        int rx = (hw * 7) / 10;
        int ry = bh - pod_h;
        if (ry > rx + 2) ry = rx + 2;
        if (rx >= 2 && ry >= 2) {
            draw_dome(sx, sy - pod_h, rx, ry, side, fog, fog_r, fog_g, fog_b, pal);
        }
    } else {
        /* Twin-shaft complex rising from a shared podium, linked by an internal skybridge */
        int pod_h = bh / 3;
        if (pod_h < 3) pod_h = 3;
        draw_prism(sx, sy, hw, hw, pod_h, side, fog, fog_r, fog_g, fog_b,
                   pal, seed, 0, 3, 0);
        if (hw >= 3) {
            int tw = (hw * 3) / 8;
            if (tw < 1) tw = 1;
            int off = hw - tw;
            int h_a = bh - pod_h;
            int h_b = (h_a * 4) / 5;
            draw_prism(sx - off, sy - pod_h, tw, tw, h_a, side, fog, fog_r, fog_g, fog_b,
                       pal, seed + 11u, facade, 6, 0);
            draw_prism(sx + off, sy - pod_h, tw, tw, h_b, side, fog, fog_r, fog_g, fog_b,
                       pal, seed + 13u, facade, 5, 0);
            if (h_b >= 8 && off >= 3) {
                int br_h = h_b / 8;
                if (br_h < 2) br_h = 2;
                if (br_h > 4) br_h = 4;
                int br_y = sy - pod_h - (h_b * 3) / 5;
                draw_skybridge(sx - off + tw, sx + off - tw, br_y, br_h,
                               fog, fog_r, fog_g, fog_b, pal);
            }
            if (tier >= 1 && h_a >= 10) {
                draw_crown(sx - off, sy - pod_h - h_a, tw, h_a / 5, fog, fog_r, fog_g, fog_b,
                           pal, seed + 23u);
            }
        }
    }
}

static void draw_urban_blocks(const FrameCtx *c) {
    static const ArchPalette PAL_VALLEY = {
        11.0f, 22.0f, 44.0f,   /* front */
        19.0f, 38.0f, 68.0f,   /* side */
        58.0f, 152.0f, 198.0f, /* rim */
        72.0f, 218.0f, 248.0f, /* primary window (cyan) */
        235.0f, 182.0f, 112.0f,/* secondary accent (warm amber) */
        0
    };
    static const ArchPalette PAL_COAST = {
        24.0f, 16.0f, 38.0f,   /* front */
        42.0f, 24.0f, 50.0f,   /* side */
        155.0f, 76.0f, 94.0f,  /* rim */
        248.0f, 162.0f, 96.0f, /* primary window (sunset amber) */
        245.0f, 108.0f, 148.0f,/* secondary accent (coral-magenta) */
        0
    };
    static const ArchPalette PAL_ALPINE = {
        16.0f, 32.0f, 54.0f,   /* front */
        28.0f, 52.0f, 78.0f,   /* side */
        96.0f, 174.0f, 208.0f, /* rim */
        108.0f, 238.0f, 222.0f,/* primary window (aurora mint-cyan) */
        175.0f, 228.0f, 255.0f,/* secondary accent (ice blue) */
        1
    };

    float travel = c->journey_t * TRAVEL_SPEED;
    int base_row = floor_i(travel / BLOCK_SPACING);
    float depth_k = DEPTH_BASE * c->cam_scale;
    float x_k = BLOCK_X_SCALE / c->cam_scale;

    for (int i = NUM_BLOCK_ROWS - 1; i >= 0; i--) {
        int row_id = base_row + i;

        /* Skip initial rows so city blocks emerge smoothly from horizon fog after intro */
        if (row_id < 7) continue;

        float z = (float)row_id * BLOCK_SPACING - travel + 0.55f;
        if (z < 0.34f) continue;

        float dy = depth_k / z;
        int sy = c->horizon + (int)dy;
        if (sy <= c->horizon + 1 || sy >= c->h + 44) continue;

        float norm_y = clamp_f(dy / c->ground_h, 0.0f, 1.0f);
        float road_cx = road_center_x(c, 1.0f - norm_y);
        float px_per_u = dy * x_k;
        float fog = depth_fog(z * c->w_scale);
        if (fog < 0.025f) continue;

        /* Lock scene and urban district at row birth time (zero morphing or sinking) */
        float row_t = (float)row_id * (BLOCK_SPACING / TRAVEL_SPEED);
        float rv, rc, ra;
        get_scene_weights(row_t, &rv, &rc, &ra);

        int scene_id = (rc > 0.50f) ? 1 : ((ra > 0.50f) ? 2 : 0);
        const ArchPalette *pal = (scene_id == 1) ? &PAL_COAST
                               : (scene_id == 2 ? &PAL_ALPINE : &PAL_VALLEY);

        int district_id = floor_i((float)row_id / 6.0f);
        int br_h = (int)(0.16f * px_per_u);
        if (br_h > 5) br_h = 5;

        for (int side = -1; side <= 1; side += 2) {
            /* Keep ocean side open on Sunset Coast for uninterrupted sun reflection */
            if (side > 0 && rc > 0.30f) continue;

            uint32_t dist_h = hash_u32((uint32_t)(district_id * 97 + (side < 0 ? 13 : 29)));
            int zone = (int)(dist_h % 3u); /* 0=Downtown, 1=Civic Campus, 2=Industrial */

            /* Precompute the 3 lateral tiers aligned to the ground street grid */
            TierSlot slots[3];
            for (int tier = 0; tier < 3; tier++) {
                slots[tier].present = 0;

                uint32_t seed = (uint32_t)(row_id * 29 + tier * 7 + (side < 0 ? 3 : 17));
                uint32_t h0 = hash_u32(seed);
                uint32_t occ = h0 & 7u;

                if (tier == 0) {
                    if (zone == 1 && occ < 3u) continue;
                    if (zone != 1 && occ < 2u) continue;
                } else if (tier == 1) {
                    if (zone == 0 && occ == 0u) continue;
                    if (zone != 0 && occ < 2u) continue;
                } else {
                    if (zone == 1 && occ < 3u) continue;
                    if (zone != 1 && occ < 2u) continue;
                }

                int archetype = (int)((h0 >> 4) % 5u);
                if (zone == 1 && (h0 & 1u)) archetype = 3;
                if (zone == 2 && archetype == 3) archetype = 1;
                if (scene_id == 1 && tier == 0) archetype = 3;
                if (scene_id == 2 && archetype == 4) archetype = 1;

                float w_u, h_u;
                if (tier == 0) {
                    w_u = 0.38f + hash_f(seed + 2u) * 0.20f;
                    h_u = (zone == 0 ? 0.72f : 0.52f) + hash_f(seed + 3u) * 0.55f;
                } else if (tier == 1) {
                    w_u = 0.48f + hash_f(seed + 2u) * 0.30f;
                    h_u = (zone == 1 ? 1.15f : 1.55f) + hash_f(seed + 3u) * 1.25f;
                } else {
                    w_u = 0.78f + hash_f(seed + 2u) * 0.52f;
                    h_u = (zone == 1 ? 2.05f : 2.65f) + hash_f(seed + 3u) * 1.95f;
                }
                if (scene_id == 1) h_u *= 0.82f;

                int hw = (int)(w_u * px_per_u);
                int bh = (int)(h_u * px_per_u);
                if (hw < 1) hw = 1;
                if (bh < 3) continue;

                float lat_min = (tier == 0) ? 1.92f : (tier == 1 ? 3.18f : 5.05f);
                float lat_rng = (tier == 0) ? 0.28f : (tier == 1 ? 0.68f : 1.65f);
                float lateral = lat_min + hash_f(seed + 1u) * lat_rng;

                slots[tier].present   = 1;
                slots[tier].sx        = (int)(road_cx + (float)side * lateral * px_per_u);
                slots[tier].hw        = hw;
                slots[tier].bh        = bh;
                slots[tier].archetype = archetype;
                slots[tier].fog       = fog * (tier == 2 ? 0.74f : (tier == 1 ? 0.89f : 1.0f));
                slots[tier].seed      = seed;
            }

            /* Draw outer-to-inner (tier 2 -> bridge -> tier 1 -> bridge -> tier 0) */
            for (int tier = 2; tier >= 0; tier--) {
                if (slots[tier].present) {
                    draw_kitbash_building(&slots[tier], sy, side, tier, scene_id,
                                          c->fog_r, c->fog_g, c->fog_b, pal);
                }

                /* Inter-tier elevated skybridge linking outer building to inner building */
                if (tier > 0 && br_h >= 2 && slots[tier].present && slots[tier - 1].present) {
                    uint32_t bh_hash = hash_u32(slots[tier].seed ^ 0x51a7u);
                    int want_bridge = (tier == 2)
                        ? ((zone == 0 || scene_id == 2) && (bh_hash & 3u) == 0u)
                        : ((zone != 1 || scene_id == 2) && (bh_hash & 1u) == 0u);
                    if (want_bridge) {
                        int min_h = slots[tier].bh < slots[tier - 1].bh
                                  ? slots[tier].bh : slots[tier - 1].bh;
                        if (min_h >= 10) {
                            int y_br = sy - (min_h * 58) / 100;
                            int xa = slots[tier].sx - side * (slots[tier].hw / 4);
                            int xb = slots[tier - 1].sx;
                            float br_fog = 0.5f * (slots[tier].fog + slots[tier - 1].fog);
                            draw_skybridge(xa, xb, y_br, br_h, br_fog,
                                           c->fog_r, c->fog_g, c->fog_b, pal);
                        }
                    }
                }
            }
        }
    }
}

/* --- Gentle drifting alpine snow (Aurora Alpine scene) --- */

static void draw_snow(const FrameCtx *c) {
    if (c->w_alp <= 0.01f) return;

    for (int i = 0; i < NUM_SNOW; i++) {
        uint32_t id = (uint32_t)(i + 53) * 7u;
        float x0 = hash_f(id) * (float)c->w;
        float y0 = hash_f(id + 1u) * (float)c->h;
        float spd = 18.0f + hash_f(id + 2u) * 26.0f;
        float drift = fast_sin(c->t * 1.2f + hash_f(id + 3u) * 6.283f) * 14.0f;

        int sx = (int)wrap_f(x0 + drift - c->journey_t * 12.0f, (float)c->w);
        int sy = (int)wrap_f(y0 + c->t * spd,           (float)c->h);

        float a = (0.40f + 0.35f * hash_f(id + 4u)) * c->w_alp;
        blend_alpha(sx, sy, 210, 240, 255, a);
    }
}

/* --- Retro-futuristic flying hover-glider (rear 3rd-person view) --- */

static void draw_vehicle(const FrameCtx *c) {
    float enter = c->ship_enter;
    if (enter <= 0.001f) return;

    float thr   = c->throttle;
    float boost = thr > 0.0f ? thr : 0.0f;
    float brake = thr < 0.0f ? -thr : 0.0f;

    /* Constant-frequency hover bob (no phase-sweep jitter during throttle ramps) */
    float bob = fast_sin(c->t * 2.5f) * (2.2f - boost * 0.45f);
    float steer_scale = lerp_f(0.75f, 1.0f, c->w_scale);
    float raw_dx = (c->curve * 15.0f + fast_sin(c->t * 0.85f) * 5.0f) * c->w_scale
                 + c->steer * 24.0f * steer_scale;
    float max_dx = (float)(c->w / 2) - 22.0f;
    if (max_dx < 8.0f) max_dx = 8.0f;

    float ship_target_y = (float)c->horizon + c->ground_h * (44.0f / BASE_GROUND_H) - thr * 4.5f;
    float cx_f = (float)(c->w / 2) + clamp_f(raw_dx, -max_dx, max_dx);
    float cy_f = lerp_f((float)(c->h + 24), ship_target_y, enter) + bob;

    int cx = round_i(cx_f);
    int cy = round_i(cy_f);
    float bank = c->curve * 0.24f + c->steer * 0.16f;

    /* Soft ground shadow underneath the craft */
    int shadow_y = round_i(lerp_f((float)(c->h + 28), ship_target_y + 19.0f, enter));
    int shadow_w = (int)(17.0f - bob * 0.5f - thr * 1.5f);
    for (int dy = -2; dy <= 2; dy++) {
        int row_w = shadow_w - (dy < 0 ? -dy : dy) * 4;
        for (int dx = -row_w; dx <= row_w; dx++) {
            blend_alpha(cx + dx, shadow_y + dy, 0, 4, 14, 0.36f * enter);
        }
    }

    /* Soft aerodynamic wingtip contrails curving with flight path and speed */
    int trail_len = 15 + (int)(boost * 7.0f - brake * 5.0f);
    float trail_base = (0.34f + boost * 0.16f - brake * 0.14f) * enter;
    float trail_step_y = 0.85f + boost * 0.15f;
    for (int side = -1; side <= 1; side += 2) {
        float tip_x = cx_f + (float)(side * 19);
        float tip_y = cy_f + 4.5f + (float)(side * 19) * bank;

        for (int s = 1; s <= trail_len; s++) {
            float u = (float)s / (float)trail_len;
            float fade = (1.0f - u) * (1.0f - u) * trail_base;
            int px = (int)(tip_x - (c->curve + c->steer * 0.6f) * u * u * 7.5f + (float)side * u * 2.5f);
            int py = (int)(tip_y + (float)s * trail_step_y);
            blend_alpha(px, py, 160, 232, 255, fade);
            if (s < trail_len / 2) {
                blend_alpha(px - side, py, 120, 210, 250, fade * 0.55f);
            }
        }
    }

    /* Swept delta wings with gentle banking tilt and subtle braking trim */
    for (int dx = -20; dx <= 20; dx++) {
        int adx = dx < 0 ? -dx : dx;
        int tilt_y = (int)((float)dx * bank);
        int wy_top = cy - 1 + (adx / 5) + tilt_y;
        int wy_bot = cy + 3 + (adx / 8) + tilt_y;

        for (int y = wy_top; y <= wy_bot; y++) {
            int r = 24, g = 52, b = 88;
            if (y == wy_top) {
                r = 120; g = 215; b = 250;
            } else if (y == wy_bot) {
                r = 12; g = 26; b = 52;
                if (brake > 0.05f && adx >= 6 && adx <= 15) {
                    r += (int)(195.0f * brake);
                    g += (int)(72.0f  * brake);
                    b += (int)(32.0f  * brake);
                }
            }
            if (adx >= 17) {
                r = 40; g = 225; b = 255;
            }
            put_px(cx + dx, y, r, g, b);
        }
    }

    /* Central fuselage body */
    for (int dy = -5; dy <= 4; dy++) {
        int hw = (dy < 0) ? (6 + dy) : (7 - dy / 2);
        if (hw < 2) hw = 2;
        for (int dx = -hw; dx <= hw; dx++) {
            int adx = dx < 0 ? -dx : dx;
            int r = 46, g = 88, b = 132;
            if (adx <= 1 && dy <= 0) {
                r = 170; g = 235; b = 255;
            } else if (dy >= 3) {
                r = 18; g = 34; b = 64;
            }
            put_px(cx + dx, cy + dy, r, g, b);
        }
    }

    /* Glossy cockpit canopy */
    for (int dy = -4; dy <= -1; dy++) {
        int hw = (dy == -4) ? 2 : 3;
        for (int dx = -hw; dx <= hw; dx++) {
            int r = 10, g = 32, b = 66;
            if (dx == -1 && dy <= -2) { r = 110; g = 230; b = 255; }
            put_px(cx + dx, cy + dy, r, g, b);
        }
    }

    /* Twin rear ion thrusters with steady pulse, boost afterburner plumes, and brake dimming */
    float abs_steer = c->steer < 0.0f ? -c->steer : c->steer;
    float pulse = (0.88f + 0.12f * fast_sin(c->t * 7.5f))
                * (1.0f + abs_steer * 0.12f)
                * (1.0f + boost * 0.55f - brake * 0.45f);
    int plume_len = (boost > 0.02f) ? (3 + (int)(boost * 11.0f)) : 0;
    int glow_y1 = 3 + (int)(boost * 3.0f);

    for (int side = -1; side <= 1; side += 2) {
        int tx = cx + side * 4;
        int ty = cy + 3 + (int)((float)(side * 4) * bank);

        int core_r = (int)lerp_f(200.0f, 255.0f, boost) - (int)(65.0f * brake);
        int core_g = (int)lerp_f(248.0f, 255.0f, boost) - (int)(45.0f * brake);
        int core_b = 255 - (int)(30.0f * brake);
        put_px(tx, ty, core_r, core_g, core_b);
        put_px(tx + side, ty,
               90 + (int)(95.0f * boost) - (int)(35.0f * brake),
               220 + (int)(35.0f * boost) - (int)(40.0f * brake),
               255 - (int)(25.0f * brake));

        /* Tapered afterburner ion plume trailing beneath each nozzle during boost */
        if (plume_len > 0) {
            float sway_k = (c->curve + c->steer * 0.6f) * 3.2f;
            for (int py_off = 1; py_off <= plume_len; py_off++) {
                float u = (float)py_off / (float)(plume_len + 1);
                float k = (1.0f - u) * (1.0f - u) * boost * enter
                        * (0.90f + 0.10f * fast_sin(c->t * 12.0f + (float)(py_off + side)));
                int px = tx - (int)(sway_k * u * u);
                int py = ty + py_off;

                blend_add(px, py,
                          (int)(165.0f * k),
                          (int)(235.0f * k),
                          (int)(255.0f * k));
                if (u < 0.65f) {
                    float edge_k = k * 0.55f;
                    blend_add(px - 1, py, (int)(45.0f * edge_k), (int)(175.0f * edge_k), (int)(245.0f * edge_k));
                    blend_add(px + 1, py, (int)(45.0f * edge_k), (int)(175.0f * edge_k), (int)(245.0f * edge_k));
                }
            }
        }

        for (int gy = -2; gy <= glow_y1; gy++) {
            for (int gx = -2; gx <= 2; gx++) {
                float d2 = (float)(gx * gx + gy * gy);
                float glow = (1.0f / (1.0f + d2 * 0.75f)) * pulse * enter;
                blend_add(tx + gx, ty + gy,
                          (int)((35.0f + 55.0f * boost) * glow),
                          (int)((145.0f + 45.0f * boost) * glow),
                          (int)(205.0f * glow));
            }
        }
    }
}

/* --- Main continuous multi-scene journey pipeline --- */

static void init_frame_ctx(float t, float jt, float s, float thr, FrameCtx *c) {
    c->w           = fb_w;
    c->h           = fb_h;
    c->horizon     = (fb_h * BASE_HORIZON + BASE_H / 2) / BASE_H;
    c->ground_h    = (float)(fb_h - c->horizon);
    c->w_scale     = (float)fb_w / (float)BASE_W;
    c->sky_scale   = (float)c->horizon / (float)BASE_HORIZON;
    c->cam_scale   = (c->ground_h / BASE_GROUND_H) / c->w_scale;

    c->t           = t;
    c->journey_t   = jt;
    c->steer       = clamp_f(s, -1.0f, 1.0f);
    c->throttle    = clamp_f(thr, -1.0f, 1.0f);
    c->ship_enter  = smoothstep(0.0f, 1.3f, t);
    c->world_vis   = smoothstep(0.0f, 3.0f, t);
    c->birds_vis   = smoothstep(2.5f, 5.5f, t);

    get_scene_weights(jt, &c->w_val, &c->w_coast, &c->w_alp);

    c->curve       = c->world_vis * (fast_sin(jt * 0.24f) * 1.0f + fast_sin(jt * 0.11f + 1.1f) * 0.55f);
    c->curve_drift = c->world_vis * (fast_sin(jt * 0.11f) * 2.4f + c->steer * 0.45f);
    c->sun_x       = (float)fb_w * 0.7375f - c->curve_drift * 5.0f * c->w_scale;

    c->fog_r = (int)scene_mix(c, 8.0f,  54.0f, 14.0f);
    c->fog_g = (int)scene_mix(c, 46.0f, 34.0f, 52.0f);
    c->fog_b = (int)scene_mix(c, 76.0f, 68.0f, 86.0f);
}

static void render_journey(float t, float jt, float s, float thr) {
    FrameCtx ctx;
    init_frame_ctx(t, jt, s, thr, &ctx);

    draw_sky(&ctx);
    draw_stars(&ctx);
    draw_aurora(&ctx);
    draw_sunset_sun(&ctx);
    draw_clouds(&ctx);
    draw_mountains(&ctx);
    draw_birds(&ctx);
    draw_ground(&ctx);
    draw_urban_blocks(&ctx);
    draw_snow(&ctx);
    draw_vehicle(&ctx);
}

/* --- Exported WebAssembly entry points --- */

uint32_t *get_fb(void) {
    return fb;
}

uint32_t resize(int vw, int vh) {
    if (vw < 1) vw = 1;
    if (vh < 1) vh = 1;
    float aspect = (float)vw / (float)vh;
    int w = BASE_W;
    int h = BASE_H;
    if (aspect < (float)BASE_W / (float)BASE_H) {
        /* Keep total pixel count near BASE_PIXELS on portrait displays */
        w = round_i(sqrt_f((float)BASE_PIXELS * aspect));
        if (w < 128) w = 128;
        if (w > MAX_W) w = MAX_W;
        h = round_i((float)w / aspect);
        if (h > MAX_H) {
            h = MAX_H;
            w = round_i((float)h * aspect);
            if (w < 64) w = 64;
            if (w > MAX_W) w = MAX_W;
        }
        w &= ~1;
        h &= ~1;
    }
    if (w < 64 || h < 64 || w > MAX_W || h > MAX_H || w * h > MAX_PIXELS) {
        w = BASE_W;
        h = BASE_H;
    }
    /* Absorb small mobile browser chrome height shifts without reallocating canvas */
    if (fb_ready) {
        int dw = w - fb_w;
        int dh = h - fb_h;
        if (dw < 0) dw = -dw;
        if (dh < 0) dh = -dh;
        if (dw <= 8 && dh <= 16) {
            return ((uint32_t)fb_w << 16) | (uint32_t)fb_h;
        }
    }
    if (w != fb_w || h != fb_h) {
        fb_w = w;
        fb_h = h;
        has_rendered = 0;
    }
    fb_ready = 1;
    return ((uint32_t)fb_w << 16) | (uint32_t)fb_h;
}

void on_ptr(int type, int id, float x, float y, float vw, float vh) {
    if (type == 0) {
        if (!drag_active && x == x && y == y) {
            drag_active = 1;
            drag_id = id;
            drag_start_x = x;
            drag_start_y = y;
            drag_start_steer = steer;
            drag_start_throttle = throttle;
        }
    } else if (type == 1) {
        if (drag_active && drag_id == id && x == x && y == y) {
            float span_x = (vw > 0.0f ? vw : 320.0f) * 0.45f;
            if (span_x < 120.0f) span_x = 120.0f;
            target_steer = clamp_f(drag_start_steer + (x - drag_start_x) / span_x, -1.0f, 1.0f);

            /* Drag up accelerates (+1), drag down decelerates (-1), with vertical deadzone */
            float dy = drag_start_y - y;
            float eff_dy = 0.0f;
            if (dy > 12.0f) eff_dy = dy - 12.0f;
            else if (dy < -12.0f) eff_dy = dy + 12.0f;
            float span_y = (vh > 0.0f ? vh : 180.0f) * 0.35f;
            if (span_y < 90.0f) span_y = 90.0f;
            target_throttle = clamp_f(drag_start_throttle + eff_dy / span_y, -1.0f, 1.0f);
        }
    } else {
        if (drag_active && drag_id == id) {
            drag_active = 0;
            if (!key_left && !key_right) target_steer = 0.0f;
            if (!key_up && !key_down) target_throttle = 0.0f;
        }
    }
}

void on_key(int dir, int down) {
    if (dir == -1) {
        key_left = (down != 0);
    } else if (dir == 1) {
        key_right = (down != 0);
    } else if (dir == 2) {
        key_up = (down != 0);
    } else if (dir == -2) {
        key_down = (down != 0);
    } else {
        key_left = 0;
        key_right = 0;
        key_up = 0;
        key_down = 0;
        drag_active = 0;
        target_steer = 0.0f;
        target_throttle = 0.0f;
    }
}

int tick(float dt) {
    if (!(dt > 0.0f)) dt = 0.0f;
    if (dt > 0.1f) dt = 0.1f;

    /* Pace rendering to <= 60 Hz on 90/120 Hz mobile displays while keeping 60 Hz native */
    frame_accum += dt;
    if (has_rendered && frame_accum < MIN_FRAME_DT) {
        return 0;
    }
    float step = frame_accum;
    if (step > 0.1f) step = 0.1f;
    frame_accum = 0.0f;
    has_rendered = 1;

    elapsed += step;
    if (elapsed > 45045.0f) {
        elapsed -= 45000.0f;
    }

    int key_dir = key_right - key_left;
    if (key_dir != 0) {
        target_steer = clamp_f(target_steer + (float)key_dir * step * 1.6f, -1.0f, 1.0f);
    } else if (!drag_active) {
        target_steer = 0.0f;
    }

    int thr_dir = key_up - key_down;
    if (thr_dir != 0) {
        target_throttle = clamp_f(target_throttle + (float)thr_dir * step * 1.8f, -1.0f, 1.0f);
    } else if (!drag_active) {
        target_throttle = 0.0f;
    }

    float k = step * 4.5f;
    if (k > 1.0f) k = 1.0f;
    steer += (target_steer - steer) * k;
    if (target_steer == 0.0f && steer > -0.0005f && steer < 0.0005f) {
        steer = 0.0f;
    }

    float tk = step * (target_throttle == 0.0f ? 2.8f : 4.5f);
    if (tk > 1.0f) tk = 1.0f;
    throttle += (target_throttle - throttle) * tk;
    if (target_throttle == 0.0f && throttle > -0.0005f && throttle < 0.0005f) {
        throttle = 0.0f;
    }

    /* Integrate spatial journey time smoothly so scenes and blocks stay synchronized */
    float speed_mult = (throttle >= 0.0f)
        ? (1.0f + throttle * 0.90f)
        : (1.0f + throttle * 0.55f);
    journey_t += step * speed_mult;
    if (journey_t > 45045.0f) {
        journey_t -= 45000.0f;
    }

    render_journey(elapsed, journey_t, steer, throttle);
    return 1;
}