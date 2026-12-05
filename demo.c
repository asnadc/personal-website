#include <stdint.h>
#include <stddef.h>

#define BASE_W 320
#define BASE_H 180
#define BASE_HORIZON 104
#define BASE_GROUND_H ((float)(BASE_H - BASE_HORIZON))

#define MAX_W 320
#define MAX_H 420
#define MAX_PIXELS 81920

#define NUM_STARS 150
#define NUM_TREE_ROWS 14
#define NUM_BIRDS 7
#define NUM_SNOW 72
#define NUM_CLOUDS 8

#define CYCLE_LEN 45.0f
#define TRAVEL_SPEED 3.8f

/* Freestanding memory primitives (kept by LTO only if LLVM emits calls) */
void *memcpy(void *dst, const void *src, size_t n) {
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

/* Persistent simulation and input state */
static float elapsed = 0.0f;
static float steer = 0.0f;
static float target_steer = 0.0f;
static int key_left = 0;
static int key_right = 0;
static int drag_active = 0;
static int drag_id = 0;
static float drag_start_x = 0.0f;
static float drag_start_steer = 0.0f;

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
    float steer;
    float ship_enter;
    float world_vis;
    float tree_growth;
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
    if (x <= 0.0f) return 0.0f;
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

/* Smooth periodic biome weights summing to 1.0: Valley -> Coast -> Alpine */
static void get_biomes(float t, float *w_val, float *w_coast, float *w_alp) {
    if (t < 0.0f) t = 0.0f;
    float ct = wrap_f(t, CYCLE_LEN);

    float to_coast = smoothstep(11.0f, 15.0f, ct);
    float to_alp   = smoothstep(26.0f, 30.0f, ct);
    float to_val   = smoothstep(41.0f, 45.0f, ct);

    *w_coast = to_coast * (1.0f - to_alp);
    *w_alp   = to_alp * (1.0f - to_val);
    *w_val   = 1.0f - *w_coast - *w_alp;
}

static float biome_mix(const FrameCtx *c, float val, float coast, float alp) {
    return c->w_val * val + c->w_coast * coast + c->w_alp * alp;
}

static inline float road_center_x(const FrameCtx *c, float inv_y) {
    return (float)(c->w / 2) + c->curve * inv_y * inv_y * (56.0f * c->w_scale);
}

static inline float depth_fog(float depth) {
    return 1.0f / (1.0f + depth * depth * 0.015f);
}

/* --- Drawing primitives --- */

static void put_px(int x, int y, int r, int g, int b) {
    if (x < 0 || x >= fb_w || y < 0 || y >= fb_h) return;
    int scan = (y & 1) ? 7 : 8;
    fb[y * fb_w + x] = rgba((r * scan) >> 3, (g * scan) >> 3, (b * scan) >> 3);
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
    uint32_t col = rgba((r * scan) >> 3, (g * scan) >> 3, (b * scan) >> 3);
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

    float copper_strength = lerp_f(1.0f, biome_mix(c, 0.34f, 0.12f, 0.08f), c->world_vis);
    float hg_r = lerp_f(42.0f,  biome_mix(c, 54.0f,  165.0f, 48.0f),  c->world_vis);
    float hg_g = lerp_f(175.0f, biome_mix(c, 175.0f, 88.0f,  165.0f), c->world_vis);
    float hg_b = lerp_f(215.0f, biome_mix(c, 195.0f, 76.0f,  210.0f), c->world_vis);
    int hg_band = (int)(18.0f * sy);
    if (hg_band < 18) hg_band = 18;

    for (int y = 0; y <= c->horizon; y++) {
        float ny = (float)y / (float)c->horizon;
        float ny2 = ny * ny;

        float sky_r = biome_mix(c, 4.0f  + ny2 * 26.0f,  14.0f + ny2 * 96.0f, 2.0f  + ny2 * 14.0f);
        float sky_g = biome_mix(c, 14.0f + ny2 * 88.0f,  12.0f + ny2 * 48.0f, 10.0f + ny2 * 52.0f);
        float sky_b = biome_mix(c, 34.0f + ny  * 108.0f, 46.0f + ny  * 68.0f, 28.0f + ny  * 86.0f);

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
        uint32_t *row = &fb[y * c->w];
        for (int x = 0; x < c->w; x++) {
            int d = bayer_row[x & 3];
            row[x] = rgba(((sr + d) * scan) >> 3,
                          ((sg + d) * scan) >> 3,
                          ((sb + d) * scan) >> 3);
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
    float star_vis = lerp_f(1.0f, biome_mix(c, 0.55f, 0.18f, 0.85f), c->world_vis);
    float cx = (float)(c->w / 2);
    float cy = (float)c->horizon - 16.0f * c->sky_scale;
    float sx_k = 95.0f * c->w_scale;
    float sy_k = 65.0f * c->sky_scale;

    for (int i = 0; i < NUM_STARS; i++) {
        uint32_t id = (uint32_t)(i + 1) * 3u;
        float sx0 = (hash_f(id) - 0.5f) * 2.4f;
        float sy0 = (hash_f(id + 1u) - 0.5f) * 1.4f;
        float z0  = hash_f(id + 2u);

        float speed = 0.20f + (float)(i & 3) * 0.05f;
        float pz = z0 - c->t * speed;
        pz -= (float)floor_i(pz);
        pz += 0.03f;

        float bright = 1.03f - pz;
        bright = bright * bright * star_vis;

        for (int s = 0; s < 3; s++) {
            float tz = pz + (float)s * 0.016f;
            int px = (int)(cx + (sx0 / tz) * sx_k);
            int py = (int)(cy + (sy0 / tz) * sy_k);
            if (py >= c->horizon) continue;

            float fade = (s == 0) ? 1.0f : (s == 1 ? 0.48f : 0.20f);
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

    for (int x = 0; x < c->w; x++) {
        float fx = (float)x * 0.025f;
        float wave1 = (fast_sin(fx * 1.4f + c->t * 0.38f) * 14.0f
                     + fast_sin(fx * 3.1f - c->t * 0.24f) * 6.0f) * sy;
        float wave2 = fast_sin(fx * 1.9f - c->t * 0.31f + 2.0f) * 11.0f * sy;

        float base_y1 = 30.0f * sy + wave1;
        float base_y2 = 46.0f * sy + wave2;
        float shimmer = 0.65f + 0.35f * fast_sin(fx * 4.5f + c->t * 0.7f);

        int y_min = floor_i((base_y1 - band1_lo < base_y2 - band2_lo)
                            ? (base_y1 - band1_lo) : (base_y2 - band2_lo));
        int y_max = floor_i((base_y1 + band1_hi > base_y2 + band2_hi)
                            ? (base_y1 + band1_hi) : (base_y2 + band2_hi)) + 1;
        if (y_min < 6) y_min = 6;
        if (y_max > c->horizon - 12) y_max = c->horizon - 12;

        for (int y = y_min; y < y_max; y++) {
            float d1 = (float)y - base_y1;
            float d2 = (float)y - base_y2;

            float a1 = (d1 > -band1_lo && d1 < band1_hi)
                ? (1.0f - (d1 < 0.0f ? -d1 / band1_lo : d1 / band1_hi)) : 0.0f;
            float a2 = (d2 > -band2_lo && d2 < band2_hi)
                ? (1.0f - (d2 < 0.0f ? -d2 / band2_lo : d2 / band2_hi)) : 0.0f;

            float intensity = (a1 * a1 * 0.75f + a2 * a2 * 0.55f) * shimmer * c->w_alp;
            if (intensity <= 0.02f) continue;

            int ar = (int)(18.0f * intensity);
            int ag = (int)(155.0f * intensity);
            int ab = (int)(135.0f * intensity + a2 * 55.0f * c->w_alp);
            blend_add(x, y, ar, ag, ab);
        }
    }
}

static void draw_sunset_sun(const FrameCtx *c) {
    if (c->w_coast <= 0.01f) return;

    int sun_x = (int)c->sun_x;
    int rad = (int)(21.0f * lerp_f(0.80f, 1.0f, c->w_scale));
    int sun_y = c->horizon - (rad * 11) / 21;

    for (int y = sun_y - rad; y <= c->horizon; y++) {
        if (y < 0 || y > c->horizon) continue;
        int dy = y - sun_y;

        if (dy > 4) {
            int slice = dy % 4;
            if (slice == 0 || (dy > 11 && slice == 1)) continue;
        }

        float ny = clamp_f((float)(y - (sun_y - rad)) / (float)(rad * 2), 0.0f, 1.0f);
        int sr = (int)lerp_f(255.0f, 235.0f, ny);
        int sg = (int)lerp_f(215.0f, 88.0f, ny);
        int sb = (int)lerp_f(120.0f, 75.0f, ny);

        for (int dx = -rad; dx <= rad; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= rad * rad) {
                blend_alpha(sun_x + dx, y, sr, sg, sb, 0.92f * c->w_coast);
            } else if (d2 <= (rad + 7) * (rad + 7)) {
                float halo = 1.0f - (float)(d2 - rad * rad) / (float)((rad + 7) * (rad + 7) - rad * rad);
                halo = halo * halo * 0.35f * c->w_coast;
                blend_add(sun_x + dx, y, (int)(180.0f * halo), (int)(95.0f * halo), (int)(55.0f * halo));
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

    /* Biome-blended cloud palette: top shadow & lit underside */
    int tr = (int)biome_mix(c, 14.0f, 58.0f, 22.0f);
    int tg = (int)biome_mix(c, 34.0f, 34.0f, 46.0f);
    int tb = (int)biome_mix(c, 68.0f, 74.0f, 76.0f);

    int br = (int)biome_mix(c, 36.0f,  215.0f, 70.0f);
    int bg = (int)biome_mix(c, 112.0f, 118.0f, 148.0f);
    int bb = (int)biome_mix(c, 156.0f, 110.0f, 182.0f);

    /* Keep clouds airy in Alpine pass so Aurora curtains stay prominent */
    float density = c->world_vis * biome_mix(c, 0.44f, 0.56f, 0.26f);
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

/* --- Parallax mountain silhouettes (biome-aware with snowcaps) --- */

static void draw_mountain_span(const FrameCtx *c, int x, int top_y, int y_end,
                               float denom, const RidgeStyle *st) {
    for (int y = top_y; y <= y_end; y++) {
        float k = (float)(y - top_y) / denom;
        float snow = c->w_alp * (1.0f - smoothstep(st->snow_lo, st->snow_hi, k)) * st->snow_mult;

        float r = biome_mix(c, st->val_r0 + k * st->val_rk, st->cst_r0 + k * st->cst_rk, st->alp_r0 + k * st->alp_rk);
        float g = biome_mix(c, st->val_g0 + k * st->val_gk, st->cst_g0 + k * st->cst_gk, st->alp_g0 + k * st->alp_gk);
        float b = biome_mix(c, st->val_b0 + k * st->val_bk, st->cst_b0 + k * st->cst_bk, st->alp_b0 + k * st->alp_bk);

        put_px(x, y,
               (int)lerp_f(r, st->snow_r, snow),
               (int)lerp_f(g, st->snow_g, snow),
               (int)lerp_f(b, st->snow_b, snow));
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
        draw_mountain_span(c, x, top_far,  far_end,    h_far  * m_scale + 1.0f, &FAR_RIDGE);
        draw_mountain_span(c, x, top_near, c->horizon, h_near * m_scale + 1.0f, &NEAR_RIDGE);
    }
}

/* --- Flying birds in the upper sky --- */

static void draw_birds(const FrameCtx *c) {
    float birds_vis = c->birds_vis * (1.0f - c->w_alp * 0.85f);
    if (birds_vis <= 0.01f) return;

    float wrap_w = (float)(c->w + 80);

    for (int i = 0; i < NUM_BIRDS; i++) {
        uint32_t id = (uint32_t)(i + 17) * 5u;
        float speed = 10.0f + hash_f(id) * 14.0f;
        float start_x = hash_f(id + 1u) * wrap_w;
        float base_y = (18.0f + hash_f(id + 2u) * 44.0f) * c->sky_scale;
        float phase = hash_f(id + 3u) * 6.283185f;
        int span = (i % 3 == 0) ? 5 : 4;

        float bx = wrap_f(start_x + c->t * speed, wrap_w) - 40.0f;
        float by = base_y + fast_sin(c->t * 0.9f + phase) * 3.5f;

        float flap = fast_sin(c->t * 5.0f + phase);
        int cx = (int)bx;
        int cy = (int)by;

        blend_alpha(cx,     cy, 10, 26, 48, 0.85f * birds_vis);
        blend_alpha(cx + 1, cy, 10, 26, 48, 0.85f * birds_vis);

        for (int w = 1; w <= span; w++) {
            float wf = (float)w / (float)span;
            int wy = (int)(flap * (float)span * 0.65f * wf - wf * 1.4f);
            blend_alpha(cx - w,     cy + wy, 12, 34, 58, 0.85f * birds_vis);
            blend_alpha(cx + 1 + w, cy + wy, 12, 34, 58, 0.85f * birds_vis);
            if (w == 2) {
                blend_alpha(cx - w,     cy + wy + 1, 70, 195, 235, 0.35f * birds_vis);
                blend_alpha(cx + 1 + w, cy + wy + 1, 70, 195, 235, 0.35f * birds_vis);
            }
        }
    }
}

/* --- Curving perspective ground: cyber grid -> Valley / Coast / Alpine --- */

static void draw_ground(const FrameCtx *c) {
    float sway = fast_sin(c->t * 0.4f) * 1.4f * (1.0f - c->world_vis);
    float travel = c->t * TRAVEL_SPEED;

    /* Frame-invariant horizon glow palette */
    float hgr = biome_mix(c, 22.0f,  85.0f, 32.0f);
    float hgg = biome_mix(c, 95.0f,  46.0f, 95.0f);
    float hgb = biome_mix(c, 145.0f, 54.0f, 145.0f);

    /* Frame-invariant biome road/edge/dash tint multipliers */
    float edge_tint_r = biome_mix(c, 24.0f,  185.0f, 95.0f);
    float edge_tint_g = biome_mix(c, 155.0f, 115.0f, 215.0f);
    float edge_tint_b = biome_mix(c, 195.0f, 95.0f,  245.0f);

    float dash_tint_r = biome_mix(c, 18.0f,  140.0f, 70.0f);
    float dash_tint_g = biome_mix(c, 110.0f, 90.0f,  165.0f);
    float dash_tint_b = biome_mix(c, 150.0f, 80.0f,  200.0f);

    int blend_cyber = (c->world_vis < 1.0f);
    int has_coast   = (c->w_coast > 0.0f);
    float depth_k   = 26.0f * c->cam_scale;
    float hglow_k   = 0.20f * (BASE_GROUND_H / c->ground_h);

    for (int y = c->horizon + 1; y < c->h; y++) {
        float dy = (float)(y - c->horizon);
        float norm_y = dy / c->ground_h;
        float inv_y = 1.0f - norm_y;
        float depth = depth_k / dy;
        float fog = depth_fog(depth * c->w_scale);
        float hglow = 1.0f / (1.0f + dy * hglow_k);

        float road_cx = road_center_x(c, inv_y);

        float gz = depth + travel;
        float fz = gz - (float)floor_i(gz);
        int z_line = (fz < 0.08f || fz > 0.92f);
        int cz = floor_i(gz);
        int band = (floor_i(gz * 0.65f) & 1);

        /* Row-invariant biome surface colors */
        float road_r = biome_mix(c, band ? 10.0f : 8.0f,  band ? 24.0f : 20.0f, band ? 26.0f : 22.0f);
        float road_g = biome_mix(c, band ? 24.0f : 20.0f, band ? 20.0f : 17.0f, band ? 42.0f : 36.0f);
        float road_b = biome_mix(c, band ? 44.0f : 38.0f, band ? 38.0f : 33.0f, band ? 64.0f : 56.0f);

        float vr = band ? 5.0f   : 3.0f;
        float vg = band ? 34.0f  : 26.0f;
        float vb = band ? 42.0f  : 36.0f;

        float ar = band ? 95.0f  : 80.0f;
        float ag = band ? 132.0f : 114.0f;
        float ab = band ? 164.0f : 146.0f;

        float sand_r = band ? 38.0f : 30.0f;
        float sand_g = band ? 28.0f : 22.0f;
        float sand_b = band ? 42.0f : 34.0f;

        float wave_row = has_coast ? fast_sin(depth * 2.4f - c->t * 2.2f) : 0.0f;
        float foam = 0.6f + 0.4f * wave_row;
        float foam_r = 65.0f + foam * 55.0f;
        float foam_g = 75.0f + foam * 65.0f;
        float foam_b = 95.0f + foam * 65.0f;

        int hg_add_r = (int)(hglow * hgr);
        int hg_add_g = (int)(hglow * hgg);
        int hg_add_b = (int)(hglow * hgb);

        float sun_spec_k = (0.0022f + norm_y * 0.004f) / (c->w_scale * c->w_scale);

        int scan = (y & 1) ? 7 : 8;
        const int8_t *bayer_row = BAYER[y & 3];
        uint32_t *row = &fb[y * c->w];

        for (int x = 0; x < c->w; x++) {
            float wx = ((float)x - road_cx) * depth * 0.042f + sway;
            float awx = wx < 0.0f ? -wx : wx;
            float sr, sg, sb;

            if (awx < 1.15f) {
                sr = road_r;
                sg = road_g;
                sb = road_b;

                if (awx > 1.02f) {
                    sr += edge_tint_r * fog;
                    sg += edge_tint_g * fog;
                    sb += edge_tint_b * fog;
                } else if (awx < 0.055f && band) {
                    sr += dash_tint_r * fog;
                    sg += dash_tint_g * fog;
                    sb += dash_tint_b * fog;
                }
            } else {
                float csr = 0.0f, csg = 0.0f, csb = 0.0f;
                if (has_coast) {
                    if (wx < 0.0f) {
                        csr = sand_r;
                        csg = sand_g;
                        csb = sand_b;
                    } else if (wx < 1.38f) {
                        csr = foam_r;
                        csg = foam_g;
                        csb = foam_b;
                    } else {
                        float rip = fast_sin(wx * 1.9f + depth * 2.1f - c->t * 2.4f);
                        float sun_dx = ((float)x - c->sun_x) + rip * 7.0f * c->w_scale;
                        float sun_spec = 1.0f / (1.0f + sun_dx * sun_dx * sun_spec_k);
                        float sparkle = (rip > 0.35f) ? (rip - 0.35f) * 1.4f : 0.0f;

                        csr = 10.0f + sun_spec * (165.0f + sparkle * 65.0f);
                        csg = 22.0f + sun_spec * (85.0f + sparkle * 50.0f) + (rip * 0.5f + 0.5f) * 8.0f;
                        csb = 54.0f + sun_spec * 45.0f + (rip * 0.5f + 0.5f) * 18.0f;
                    }
                }

                sr = c->w_val * vr + c->w_coast * csr + c->w_alp * ar;
                sg = c->w_val * vg + c->w_coast * csg + c->w_alp * ag;
                sb = c->w_val * vb + c->w_coast * csb + c->w_alp * ab;
            }

            int br, bg, bb;
            if (blend_cyber) {
                float fx = wx - (float)floor_i(wx);
                int x_line = (fx < 0.075f || fx > 0.925f);
                int cx = floor_i(wx);
                int checker = ((cx + cz) & 1);

                float cr = checker ? 3.0f  : 1.0f;
                float cg = checker ? 18.0f : 11.0f;
                float cb = checker ? 46.0f : 30.0f;
                if (x_line || z_line) {
                    cr += 20.0f  * fog;
                    cg += 165.0f * fog;
                    cb += 225.0f * fog;
                }
                br = (int)lerp_f(cr, sr, c->world_vis) + hg_add_r;
                bg = (int)lerp_f(cg, sg, c->world_vis) + hg_add_g;
                bb = (int)lerp_f(cb, sb, c->world_vis) + hg_add_b;
            } else {
                br = (int)sr + hg_add_r;
                bg = (int)sg + hg_add_g;
                bb = (int)sb + hg_add_b;
            }

            int d = bayer_row[x & 3] >> 1;
            row[x] = rgba(((br + d) * scan) >> 3,
                          ((bg + d) * scan) >> 3,
                          ((bb + d) * scan) >> 3);
        }
    }
}

/* --- Roadside trees (procedural pines and coastal palms) --- */

static void draw_pine(int base_x, int base_y, int height, float fog, int side,
                      float snow_amt, int fog_r, int fog_g, int fog_b) {
    if (height < 4 || base_x < -40 || base_x >= fb_w + 40) return;

    int trunk_h = height / 5;
    if (trunk_h < 2) trunk_h = 2;
    int trunk_w = height / 14;
    if (trunk_w < 1) trunk_w = 1;

    int tr = (int)lerp_f((float)fog_r, 24.0f, fog);
    int tg = (int)lerp_f((float)fog_g, 20.0f, fog);
    int tb = (int)lerp_f((float)fog_b, 26.0f, fog);

    for (int y = base_y - trunk_h; y <= base_y; y++) {
        draw_hline(base_x - trunk_w, base_x + trunk_w, y, tr, tg, tb);
    }

    int canopy_h = height - trunk_h;
    int canopy_bot = base_y - trunk_h;

    for (int tier = 0; tier < 3; tier++) {
        float t0 = (float)tier * 0.28f;
        float t1 = t0 + 0.48f;
        if (t1 > 1.0f) t1 = 1.0f;

        int y_bot = canopy_bot - (int)(t0 * (float)canopy_h);
        int y_top = canopy_bot - (int)(t1 * (float)canopy_h);
        int tier_h = y_bot - y_top;
        if (tier_h < 2) continue;

        float max_half_w = (float)height * (0.28f - (float)tier * 0.055f);

        int y_start = y_top < 0 ? 0 : y_top;
        int y_end   = y_bot >= fb_h ? (fb_h - 1) : y_bot;

        for (int y = y_start; y <= y_end; y++) {
            float prog = (float)(y - y_top) / (float)tier_h;
            int half_w = (int)(prog * max_half_w);
            int x_start = base_x - half_w;
            int x_end   = base_x + half_w;
            if (x_start < 0) x_start = 0;
            if (x_end >= fb_w) x_end = fb_w - 1;

            float tier_snow = snow_amt * (1.0f - smoothstep(0.25f, 0.72f, prog));

            for (int x = x_start; x <= x_end; x++) {
                float nx = (half_w > 0) ? (float)(x - base_x) / (float)half_w : 0.0f;
                float lit = (side < 0) ? (nx * 0.5f + 0.5f) : (-nx * 0.5f + 0.5f);
                lit = clamp_f(lit, 0.0f, 1.0f);

                float fr   = lerp_f(lerp_f(4.0f,  16.0f, lit), 165.0f, tier_snow);
                float fg   = lerp_f(lerp_f(30.0f, 92.0f, lit), 210.0f, tier_snow);
                float fb_c = lerp_f(lerp_f(42.0f, 98.0f, lit), 235.0f, tier_snow);

                put_px(x, y,
                       (int)lerp_f((float)fog_r, fr,   fog),
                       (int)lerp_f((float)fog_g, fg,   fog),
                       (int)lerp_f((float)fog_b, fb_c, fog));
            }
        }
    }
}

static void draw_palm(int base_x, int base_y, int height, float fog,
                      int fog_r, int fog_g, int fog_b) {
    if (height < 6 || base_x < -45 || base_x >= fb_w + 45) return;

    int top_x = base_x;
    int top_y = base_y - height;

    for (int i = 0; i <= height; i++) {
        float u = (float)i / (float)height;
        int tx = base_x + (int)(u * u * (float)height * 0.16f);
        int ty = base_y - i;
        int tw = (u < 0.35f) ? (height / 24 + 1) : (height / 36);
        if (i == height) top_x = tx;

        int ring = (i & 2) ? 10 : 0;
        int r = (int)lerp_f((float)fog_r, (float)(38 + ring),     fog);
        int g = (int)lerp_f((float)fog_g, (float)(26 + ring / 2), fog);
        int b = (int)lerp_f((float)fog_b, (float)(36 + ring / 2), fog);
        draw_hline(tx - tw, tx + tw, ty, r, g, b);
    }

    int frond_len = (height * 46) / 100;
    if (frond_len < 4) frond_len = 4;

    static const float frond_dir[5][2] = {
        { -1.00f, -0.35f },
        { -0.68f, -0.82f },
        {  0.08f, -0.92f },
        {  0.75f, -0.78f },
        {  1.05f, -0.30f }
    };

    for (int f = 0; f < 5; f++) {
        float dx_dir = frond_dir[f][0];
        float dy_dir = frond_dir[f][1];

        for (int s = 1; s <= frond_len; s++) {
            float u = (float)s / (float)frond_len;
            int px = top_x + (int)(dx_dir * (float)s);
            int py = top_y + (int)(dy_dir * (float)s + u * u * (float)frond_len * 0.58f);

            int r = (int)lerp_f((float)fog_r, lerp_f(14.0f, 38.0f, u), fog);
            int g = (int)lerp_f((float)fog_g, lerp_f(48.0f, 82.0f, u), fog);
            int b = (int)lerp_f((float)fog_b, lerp_f(44.0f, 64.0f, u), fog);

            put_px(px, py,     r, g, b);
            put_px(px, py + 1, r, g, b);
            if (u > 0.25f && u < 0.85f && height > 20) {
                put_px(px, py + 2, r / 2, g / 2, b / 2);
            }
        }
    }
}

static void draw_trees(const FrameCtx *c) {
    if (c->tree_growth <= 0.01f) return;

    const float spacing = 1.65f;
    float travel = c->t * TRAVEL_SPEED;
    int base_row = floor_i(travel / spacing);
    float depth_k = 26.0f * c->cam_scale;
    float tree_x_k = 0.91575f / c->cam_scale;

    for (int i = NUM_TREE_ROWS - 1; i >= 0; i--) {
        int row_id = base_row + i;
        float z = (float)row_id * spacing - travel + 0.75f;
        if (z < 0.55f) continue;

        float dy = depth_k / z;
        int sy = c->horizon + (int)dy;
        if (sy <= c->horizon + 1 || sy >= c->h + 24) continue;

        float norm_y = clamp_f(dy / c->ground_h, 0.0f, 1.0f);
        float road_cx = road_center_x(c, 1.0f - norm_y);
        float z_norm = z * c->w_scale;
        float fog = depth_fog(z_norm);

        /* Lock tree biome at row birth time so trees never morph mid-scroll */
        float row_t = (float)row_id * (spacing / TRAVEL_SPEED);
        float rv, rc, ra;
        get_biomes(row_t, &rv, &rc, &ra);

        for (int side = -1; side <= 1; side += 2) {
            if (side > 0 && rc > 0.35f) continue;

            uint32_t seed = (uint32_t)(row_id * 7 + (side < 0 ? 1 : 3));
            if ((hash_u32(seed) & 7u) == 0u) continue;

            float lateral = 1.55f + hash_f(seed + 1u) * 1.45f;
            float size_var = 0.80f + hash_f(seed + 2u) * 0.45f;

            int sx = (int)(road_cx + (float)side * lateral * dy * tree_x_k);
            int tree_h = (int)(c->tree_growth * size_var * (54.0f * c->w_scale / (z_norm * 0.42f + 0.55f)));

            if (rc > 0.5f) {
                draw_palm(sx, sy, tree_h, fog, c->fog_r, c->fog_g, c->fog_b);
            } else {
                draw_pine(sx, sy, tree_h, fog, side, ra, c->fog_r, c->fog_g, c->fog_b);
            }
        }
    }
}

/* --- Gentle drifting alpine snow (Alpine biome) --- */

static void draw_snow(const FrameCtx *c) {
    if (c->w_alp <= 0.01f) return;

    for (int i = 0; i < NUM_SNOW; i++) {
        uint32_t id = (uint32_t)(i + 53) * 7u;
        float x0 = hash_f(id) * (float)c->w;
        float y0 = hash_f(id + 1u) * (float)c->h;
        float spd = 18.0f + hash_f(id + 2u) * 26.0f;
        float drift = fast_sin(c->t * 1.2f + hash_f(id + 3u) * 6.283f) * 14.0f;

        int sx = (int)wrap_f(x0 + drift - c->t * 12.0f, (float)c->w);
        int sy = (int)wrap_f(y0 + c->t * spd,           (float)c->h);

        float a = (0.40f + 0.35f * hash_f(id + 4u)) * c->w_alp;
        blend_alpha(sx, sy, 210, 240, 255, a);
    }
}

/* --- Retro-futuristic flying hover-glider (rear 3rd-person view) --- */

static void draw_vehicle(const FrameCtx *c) {
    float enter = c->ship_enter;
    if (enter <= 0.001f) return;

    float bob = fast_sin(c->t * 2.5f) * 2.2f;
    float steer_scale = lerp_f(0.75f, 1.0f, c->w_scale);
    float raw_dx = (c->curve * 15.0f + fast_sin(c->t * 0.85f) * 5.0f) * c->w_scale
                 + c->steer * 24.0f * steer_scale;
    float max_dx = (float)(c->w / 2) - 22.0f;
    if (max_dx < 8.0f) max_dx = 8.0f;

    float ship_target_y = (float)c->horizon + c->ground_h * (44.0f / BASE_GROUND_H);
    float cx_f = (float)(c->w / 2) + clamp_f(raw_dx, -max_dx, max_dx);
    float cy_f = lerp_f((float)(c->h + 24), ship_target_y, enter) + bob;

    int cx = (int)cx_f;
    int cy = (int)cy_f;
    float bank = c->curve * 0.24f + c->steer * 0.16f;

    /* Soft ground shadow underneath the craft */
    int shadow_y = (int)lerp_f((float)(c->h + 28), ship_target_y + 19.0f, enter);
    int shadow_w = (int)(17.0f - bob * 0.5f);
    for (int dy = -2; dy <= 2; dy++) {
        int row_w = shadow_w - (dy < 0 ? -dy : dy) * 4;
        for (int dx = -row_w; dx <= row_w; dx++) {
            blend_alpha(cx + dx, shadow_y + dy, 0, 4, 14, 0.36f * enter);
        }
    }

    /* Soft aerodynamic wingtip contrails curving with flight path */
    for (int side = -1; side <= 1; side += 2) {
        float tip_x = cx_f + (float)(side * 19);
        float tip_y = cy_f + 4.5f + (float)(side * 19) * bank;

        for (int s = 1; s <= 15; s++) {
            float u = (float)s / 15.0f;
            float fade = (1.0f - u) * (1.0f - u) * 0.34f * enter;
            int px = (int)(tip_x - (c->curve + c->steer * 0.6f) * u * u * 7.5f + (float)side * u * 2.5f);
            int py = (int)(tip_y + (float)s * 0.85f);
            blend_alpha(px, py, 160, 232, 255, fade);
            if (s < 8) {
                blend_alpha(px - side, py, 120, 210, 250, fade * 0.55f);
            }
        }
    }

    /* Swept delta wings with gentle banking tilt */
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

    /* Twin rear ion thrusters with steady glow */
    float abs_steer = c->steer < 0.0f ? -c->steer : c->steer;
    float pulse = (0.88f + 0.12f * fast_sin(c->t * 7.5f)) * (1.0f + abs_steer * 0.12f);
    for (int side = -1; side <= 1; side += 2) {
        int tx = cx + side * 4;
        int ty = cy + 3 + (int)((float)(side * 4) * bank);

        put_px(tx, ty, 200, 248, 255);
        put_px(tx + side, ty, 90, 220, 255);

        for (int gy = -2; gy <= 3; gy++) {
            for (int gx = -2; gx <= 2; gx++) {
                float d2 = (float)(gx * gx + gy * gy);
                float glow = (1.0f / (1.0f + d2 * 0.75f)) * pulse * enter;
                blend_add(tx + gx, ty + gy,
                          (int)(35.0f * glow),
                          (int)(145.0f * glow),
                          (int)(205.0f * glow));
            }
        }
    }
}

/* --- Main continuous multi-biome journey pipeline --- */

static void init_frame_ctx(float t, float s, FrameCtx *c) {
    c->w           = fb_w;
    c->h           = fb_h;
    c->horizon     = (fb_h * BASE_HORIZON + BASE_H / 2) / BASE_H;
    c->ground_h    = (float)(fb_h - c->horizon);
    c->w_scale     = (float)fb_w / (float)BASE_W;
    c->sky_scale   = (float)c->horizon / (float)BASE_HORIZON;
    c->cam_scale   = (c->ground_h / BASE_GROUND_H) / c->w_scale;

    c->t           = t;
    c->steer       = clamp_f(s, -1.0f, 1.0f);
    c->ship_enter  = smoothstep(0.0f, 2.6f, t);
    c->world_vis   = smoothstep(0.0f, 7.5f, t);
    c->tree_growth = smoothstep(1.0f, 6.5f, t);
    c->birds_vis   = smoothstep(2.5f, 5.5f, t);

    get_biomes(t, &c->w_val, &c->w_coast, &c->w_alp);

    c->curve       = c->world_vis * (fast_sin(t * 0.24f) * 1.0f + fast_sin(t * 0.11f + 1.1f) * 0.55f);
    c->curve_drift = c->world_vis * (fast_sin(t * 0.11f) * 2.4f + c->steer * 0.45f);
    c->sun_x       = (float)fb_w * 0.7375f - c->curve_drift * 5.0f * c->w_scale;

    c->fog_r = (int)biome_mix(c, 8.0f,  54.0f, 14.0f);
    c->fog_g = (int)biome_mix(c, 46.0f, 34.0f, 52.0f);
    c->fog_b = (int)biome_mix(c, 76.0f, 68.0f, 86.0f);
}

static void render_journey(float t, float s) {
    FrameCtx ctx;
    init_frame_ctx(t, s, &ctx);

    draw_sky(&ctx);
    draw_stars(&ctx);
    draw_aurora(&ctx);
    draw_sunset_sun(&ctx);
    draw_clouds(&ctx);
    draw_mountains(&ctx);
    draw_birds(&ctx);
    draw_ground(&ctx);
    draw_trees(&ctx);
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
        w = round_i(sqrt_f(57600.0f * aspect));
        if (w < 180) w = 180;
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
    fb_w = w;
    fb_h = h;
    return ((uint32_t)fb_w << 16) | (uint32_t)fb_h;
}

void on_ptr(int type, int id, float x, float vw) {
    if (type == 0) {
        if (!drag_active) {
            drag_active = 1;
            drag_id = id;
            drag_start_x = x;
            drag_start_steer = steer;
        }
    } else if (type == 1) {
        if (drag_active && drag_id == id) {
            float span = (vw > 0.0f ? vw : 320.0f) * 0.45f;
            if (span < 120.0f) span = 120.0f;
            target_steer = clamp_f(drag_start_steer + (x - drag_start_x) / span, -1.0f, 1.0f);
        }
    } else {
        if (drag_active && drag_id == id) {
            drag_active = 0;
            if (!key_left && !key_right) target_steer = 0.0f;
        }
    }
}

void on_key(int dir, int down) {
    if (dir < 0) {
        key_left = (down != 0);
    } else if (dir > 0) {
        key_right = (down != 0);
    } else {
        key_left = 0;
        key_right = 0;
        drag_active = 0;
        target_steer = 0.0f;
    }
}

void tick(float dt) {
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.1f) dt = 0.1f;
    elapsed += dt;

    int key_dir = key_right - key_left;
    if (key_dir != 0) {
        target_steer = clamp_f(target_steer + (float)key_dir * dt * 1.6f, -1.0f, 1.0f);
    } else if (!drag_active) {
        target_steer = 0.0f;
    }

    float k = dt * 4.5f;
    if (k > 1.0f) k = 1.0f;
    steer += (target_steer - steer) * k;
    if (target_steer == 0.0f && steer > -0.0005f && steer < 0.0005f) {
        steer = 0.0f;
    }

    render_journey(elapsed, steer);
}