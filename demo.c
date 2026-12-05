#include <stdint.h>
#include <stddef.h>

#define W 320
#define H 180
#define HORIZON 104
#define NUM_STARS 150
#define NUM_TREE_ROWS 14
#define NUM_BIRDS 7
#define NUM_SNOW 72
#define NUM_CLOUDS 8

#define CYCLE_LEN 45.0f
#define TRAVEL_SPEED 3.8f

/* Freestanding memory primitives potentially emitted by LLVM on Wasm MVP */
__attribute__((used))
void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}

__attribute__((used))
void *memset(void *dst, int v, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    while (n--) *d++ = (uint8_t)v;
    return dst;
}

static uint32_t fb[W * H];

/* 4x4 Bayer matrix for subtle Amiga-style ordered dithering */
static const int8_t BAYER[4][4] = {
    { -8,  0, -6,  2 },
    {  4, -4,  6, -2 },
    { -5,  3, -7,  1 },
    {  7, -1,  5, -3 }
};

/* --- Freestanding math utilities (zero libm) --- */

static inline int floor_i(float x) {
    int i = (int)x;
    return (x < (float)i) ? (i - 1) : i;
}

static inline float clamp_f(float x, float lo, float hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

static inline float lerp_f(float a, float b, float t) {
    return a + (b - a) * t;
}

static inline float smoothstep(float edge0, float edge1, float x) {
    float u = clamp_f((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

static inline uint8_t clamp255(int v) {
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static inline uint32_t rgba(int r, int g, int b) {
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

static inline float fast_cos(float x) {
    return fast_sin(x + 1.57079632f);
}

static inline uint32_t hash_u32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static inline float hash_f(uint32_t seed) {
    return (float)(hash_u32(seed) & 0xFFFFu) / 65535.0f;
}

/* Smooth periodic biome weights summing to 1.0: Valley -> Coast -> Alpine */
static void get_biomes(float t, float *w_val, float *w_coast, float *w_alp) {
    if (t < 0.0f) t = 0.0f;
    float ct = t - CYCLE_LEN * (float)floor_i(t / CYCLE_LEN);

    float to_coast = smoothstep(11.0f, 15.0f, ct);
    float to_alp   = smoothstep(26.0f, 30.0f, ct);
    float to_val   = smoothstep(41.0f, 45.0f, ct);

    *w_coast = to_coast * (1.0f - to_alp);
    *w_alp   = to_alp * (1.0f - to_val);
    *w_val   = 1.0f - *w_coast - *w_alp;
}

/* --- Drawing primitives --- */

static inline void put_px(int x, int y, int r, int g, int b) {
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    int scan = (y & 1) ? 7 : 8;
    fb[y * W + x] = rgba((r * scan) >> 3, (g * scan) >> 3, (b * scan) >> 3);
}

static inline void blend_add(int x, int y, int ar, int ag, int ab) {
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    uint32_t p = fb[y * W + x];
    int r = (int)(p & 0xFFu) + ar;
    int g = (int)((p >> 8) & 0xFFu) + ag;
    int b = (int)((p >> 16) & 0xFFu) + ab;
    fb[y * W + x] = rgba(r, g, b);
}

static inline void blend_alpha(int x, int y, int sr, int sg, int sb, float a) {
    if (x < 0 || x >= W || y < 0 || y >= H || a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;
    uint32_t p = fb[y * W + x];
    int dr = (int)(p & 0xFFu);
    int dg = (int)((p >> 8) & 0xFFu);
    int db = (int)((p >> 16) & 0xFFu);
    int r = (int)((float)dr + ((float)sr - (float)dr) * a);
    int g = (int)((float)dg + ((float)sg - (float)dg) * a);
    int b = (int)((float)db + ((float)sb - (float)db) * a);
    fb[y * W + x] = rgba(r, g, b);
}

static void draw_hline(int x0, int x1, int y, int r, int g, int b) {
    if (y < 0 || y >= H) return;
    if (x0 > x1) { int tmp = x0; x0 = x1; x1 = tmp; }
    if (x1 < 0 || x0 >= W) return;
    if (x0 < 0) x0 = 0;
    if (x1 >= W) x1 = W - 1;
    int scan = (y & 1) ? 7 : 8;
    uint32_t col = rgba((r * scan) >> 3, (g * scan) >> 3, (b * scan) >> 3);
    for (int x = x0; x <= x1; x++) fb[y * W + x] = col;
}

/* --- Occasional slow shooting stars in night skies --- */

static void draw_shooting_stars(float t, float vis) {
    if (vis <= 0.05f) return;

    const float period = 7.5f;
    int idx = floor_i(t / period);
    float local_t = t - (float)idx * period;
    if (local_t > 0.85f) return;

    float u = local_t / 0.85f;
    float fade = fast_sin(u * 3.14159265f) * vis;
    if (fade <= 0.01f) return;

    uint32_t seed = (uint32_t)(idx + 11) * 19u;
    float x0 = 50.0f + hash_f(seed) * 210.0f;
    float y0 = 10.0f + hash_f(seed + 1u) * 26.0f;
    float dir = (hash_u32(seed + 2u) & 1u) ? 1.0f : -1.0f;

    float head_x = x0 + dir * u * 54.0f;
    float head_y = y0 + u * 22.0f;

    for (int s = 0; s < 14; s++) {
        float sf = 1.0f - (float)s / 14.0f;
        int px = (int)(head_x - dir * (float)s * 1.4f);
        int py = (int)(head_y - (float)s * 0.57f);
        if (py >= HORIZON - 8) continue;

        float k = sf * sf * fade;
        blend_add(px, py, (int)(160.0f * k), (int)(225.0f * k), (int)(255.0f * k));
    }
}

/* --- Stratified parallax clouds with biome-aware rim lighting --- */

static void draw_cloud_puff(int cx, int cy, int rx, int ry,
                            int tr, int tg, int tb,
                            int br, int bg, int bb, float alpha) {
    if (cx + rx < 0 || cx - rx >= W || cy + ry < 0 || cy - ry >= HORIZON) return;

    float inv_rx2 = 1.0f / (float)(rx * rx);
    float inv_ry2 = 1.0f / (float)(ry * ry);

    for (int dy = -ry; dy <= ry; dy++) {
        int y = cy + dy;
        if (y < 0 || y >= HORIZON - 2) continue;
        float ny = (float)(dy + ry) / (float)(ry * 2 + 1);
        float dy2 = (float)(dy * dy) * inv_ry2;

        /* Vertical gradient: shadowed upper body -> horizon-lit underside */
        int cr = (int)lerp_f((float)tr, (float)br, ny * ny);
        int cg = (int)lerp_f((float)tg, (float)bg, ny * ny);
        int cb = (int)lerp_f((float)tb, (float)bb, ny * ny);

        for (int dx = -rx; dx <= rx; dx++) {
            int x = cx + dx;
            if (x < 0 || x >= W) continue;
            float d2 = (float)(dx * dx) * inv_rx2 + dy2;
            if (d2 >= 1.0f) continue;

            float edge = 1.0f - d2;
            float a = alpha * clamp_f(edge * 1.65f, 0.0f, 1.0f);
            blend_alpha(x, y, cr, cg, cb, a);
        }
    }
}

static void draw_clouds(float t, float world_vis, float w_val, float w_coast, float w_alp, float curve_drift) {
    if (world_vis <= 0.01f) return;

    /* Biome-blended cloud palette: top shadow & lit underside */
    int tr = (int)(w_val * 14.0f + w_coast * 58.0f + w_alp * 22.0f);
    int tg = (int)(w_val * 34.0f + w_coast * 34.0f + w_alp * 46.0f);
    int tb = (int)(w_val * 68.0f + w_coast * 74.0f + w_alp * 76.0f);

    int br = (int)(w_val * 36.0f  + w_coast * 215.0f + w_alp * 70.0f);
    int bg = (int)(w_val * 112.0f + w_coast * 118.0f + w_alp * 148.0f);
    int bb = (int)(w_val * 156.0f + w_coast * 110.0f + w_alp * 182.0f);

    /* Keep clouds airy in Alpine pass so Aurora curtains stay prominent */
    float density = world_vis * (w_val * 0.44f + w_coast * 0.56f + w_alp * 0.26f);

    for (int i = 0; i < NUM_CLOUDS; i++) {
        uint32_t id = (uint32_t)(i + 31) * 11u;
        int near_layer = (i >= NUM_CLOUDS / 2);

        float speed = near_layer ? 4.2f : 1.9f;
        float parallax = near_layer ? 11.0f : 5.0f;
        float start_x = hash_f(id) * (float)(W + 140);
        int base_y = near_layer
            ? (44 + (int)(hash_f(id + 1u) * 28.0f))
            : (16 + (int)(hash_f(id + 1u) * 24.0f));

        float raw_x = start_x - t * speed - curve_drift * parallax;
        int cx = (int)(raw_x - (float)(W + 140) * (float)floor_i(raw_x / (float)(W + 140))) - 70;

        int rx = near_layer ? (20 + (int)(hash_f(id + 2u) * 14.0f)) : (15 + (int)(hash_f(id + 2u) * 10.0f));
        int ry = near_layer ? (5 + (int)(hash_f(id + 3u) * 3.0f))   : (3 + (int)(hash_f(id + 3u) * 2.0f));
        float a = density * (near_layer ? 1.0f : 0.72f);

        /* Three overlapping puffs form a stratified Amiga cloud bank */
        draw_cloud_puff(cx - rx / 2, base_y + 1, (rx * 3) / 4, (ry * 4) / 5, tr, tg, tb, br, bg, bb, a * 0.85f);
        draw_cloud_puff(cx + rx / 2, base_y + 1, (rx * 2) / 3, (ry * 4) / 5, tr, tg, tb, br, bg, bb, a * 0.85f);
        draw_cloud_puff(cx,          base_y - 1, rx,           ry,           tr, tg, tb, br, bg, bb, a);
    }
}

/* --- Retro sliced sunset disk (Coast biome) --- */

static void draw_sunset_sun(float w_coast, float curve_drift) {
    if (w_coast <= 0.01f) return;

    int sun_x = 236 - (int)(curve_drift * 5.0f);
    int sun_y = HORIZON - 11;
    int rad = 21;

    for (int y = sun_y - rad; y <= HORIZON; y++) {
        if (y < 0 || y > HORIZON) continue;
        int dy = y - sun_y;

        if (dy > 4) {
            int slice = (y - sun_y) % 4;
            if (slice == 0 || (dy > 11 && slice == 1)) continue;
        }

        float ny = clamp_f((float)(y - (sun_y - rad)) / (float)(rad * 2), 0.0f, 1.0f);
        int sr = (int)lerp_f(255.0f, 235.0f, ny);
        int sg = (int)lerp_f(215.0f, 88.0f, ny);
        int sb = (int)lerp_f(120.0f, 75.0f, ny);

        for (int dx = -rad; dx <= rad; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= rad * rad) {
                blend_alpha(sun_x + dx, y, sr, sg, sb, 0.92f * w_coast);
            } else if (d2 <= (rad + 7) * (rad + 7)) {
                float halo = 1.0f - (float)(d2 - rad * rad) / (float)((rad + 7) * (rad + 7) - rad * rad);
                halo = halo * halo * 0.35f * w_coast;
                blend_add(sun_x + dx, y, (int)(180.0f * halo), (int)(95.0f * halo), (int)(55.0f * halo));
            }
        }
    }
}

/* --- Flowing Aurora Borealis curtains (Alpine biome) --- */

static void draw_aurora(float t, float w_alp) {
    if (w_alp <= 0.01f) return;

    for (int x = 0; x < W; x++) {
        float fx = (float)x * 0.025f;
        float wave1 = fast_sin(fx * 1.4f + t * 0.38f) * 14.0f
                    + fast_sin(fx * 3.1f - t * 0.24f) * 6.0f;
        float wave2 = fast_sin(fx * 1.9f - t * 0.31f + 2.0f) * 11.0f;

        float base_y1 = 30.0f + wave1;
        float base_y2 = 46.0f + wave2;
        float shimmer = 0.65f + 0.35f * fast_sin(fx * 4.5f + t * 0.7f);

        for (int y = 6; y < HORIZON - 12; y++) {
            float d1 = (float)y - base_y1;
            float d2 = (float)y - base_y2;

            float a1 = (d1 > -14.0f && d1 < 26.0f)
                ? (1.0f - (d1 < 0.0f ? -d1 / 14.0f : d1 / 26.0f)) : 0.0f;
            float a2 = (d2 > -10.0f && d2 < 22.0f)
                ? (1.0f - (d2 < 0.0f ? -d2 / 10.0f : d2 / 22.0f)) : 0.0f;

            float intensity = (a1 * a1 * 0.75f + a2 * a2 * 0.55f) * shimmer * w_alp;
            if (intensity <= 0.02f) continue;

            int ar = (int)(18.0f * intensity);
            int ag = (int)(155.0f * intensity);
            int ab = (int)(135.0f * intensity + a2 * 55.0f * w_alp);
            blend_add(x, y, ar, ag, ab);
        }
    }
}

/* --- Parallax mountain silhouettes (biome-aware with snowcaps) --- */

static void draw_mountains(float world_vis, float w_val, float w_coast, float w_alp, float curve_drift) {
    if (world_vis <= 0.001f) return;

    for (int x = 0; x < W; x++) {
        float coast_mask = 1.0f - w_coast * smoothstep(110.0f, 200.0f, (float)x);
        float m_scale = world_vis * coast_mask;
        if (m_scale <= 0.02f) continue;

        float alp_boost = 1.0f + w_alp * 0.55f;

        float fx = (float)x * 0.022f + curve_drift * 0.45f;
        float h_far = (9.0f
                    + fast_sin(fx * 1.1f) * 6.0f
                    + fast_sin(fx * 2.7f + 1.3f) * 3.5f
                    + fast_sin(fx * 5.3f + 0.4f) * 1.5f) * alp_boost;
        if (h_far < 2.0f) h_far = 2.0f;
        int top_far = HORIZON - (int)(h_far * m_scale);

        for (int y = top_far; y <= HORIZON; y++) {
            float k = (float)(y - top_far) / (h_far * m_scale + 1.0f);
            float snow = w_alp * (1.0f - smoothstep(0.18f, 0.45f, k));

            float r = w_val * (4.0f + k * 6.0f) + w_coast * (24.0f + k * 16.0f) + w_alp * (16.0f + k * 14.0f);
            float g = w_val * (26.0f + k * 24.0f) + w_coast * (18.0f + k * 14.0f) + w_alp * (34.0f + k * 24.0f);
            float b = w_val * (54.0f + k * 36.0f) + w_coast * (46.0f + k * 24.0f) + w_alp * (64.0f + k * 34.0f);

            r = lerp_f(r, 175.0f, snow);
            g = lerp_f(g, 215.0f, snow);
            b = lerp_f(b, 235.0f, snow);
            put_px(x, y, (int)r, (int)g, (int)b);
        }

        float nx = (float)x * 0.036f + curve_drift * 0.95f + 2.1f;
        float h_near = (5.5f
                     + fast_sin(nx * 1.3f) * 4.2f
                     + fast_sin(nx * 3.1f + 2.0f) * 2.2f) * (1.0f + w_alp * 0.35f);
        if (h_near < 1.5f) h_near = 1.5f;
        int top_near = HORIZON - (int)(h_near * m_scale);

        for (int y = top_near; y <= HORIZON; y++) {
            float k = (float)(y - top_near) / (h_near * m_scale + 1.0f);
            float snow = w_alp * (1.0f - smoothstep(0.12f, 0.32f, k)) * 0.8f;

            float r = w_val * (3.0f + k * 4.0f) + w_coast * (16.0f + k * 10.0f) + w_alp * (10.0f + k * 10.0f);
            float g = w_val * (18.0f + k * 14.0f) + w_coast * (12.0f + k * 10.0f) + w_alp * (24.0f + k * 18.0f);
            float b = w_val * (34.0f + k * 22.0f) + w_coast * (30.0f + k * 16.0f) + w_alp * (46.0f + k * 24.0f);

            r = lerp_f(r, 150.0f, snow);
            g = lerp_f(g, 198.0f, snow);
            b = lerp_f(b, 224.0f, snow);
            put_px(x, y, (int)r, (int)g, (int)b);
        }
    }
}

/* --- Procedural pixel-art pine tree (with optional Alpine frost) --- */

static void draw_pine(int base_x, int base_y, int height, float fog, int side, float snow_amt, int fog_r, int fog_g, int fog_b) {
    if (height < 4) return;
    if (base_x < -40 || base_x >= W + 40) return;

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

        for (int y = y_top; y <= y_bot; y++) {
            if (y < 0 || y >= H) continue;
            float prog = (float)(y - y_top) / (float)tier_h;
            int half_w = (int)(prog * max_half_w);
            int x_start = base_x - half_w;
            int x_end = base_x + half_w;

            float tier_snow = snow_amt * (1.0f - smoothstep(0.25f, 0.72f, prog));

            for (int x = x_start; x <= x_end; x++) {
                if (x < 0 || x >= W) continue;
                float nx = (half_w > 0) ? (float)(x - base_x) / (float)half_w : 0.0f;
                float lit = (side < 0) ? (nx * 0.5f + 0.5f) : (-nx * 0.5f + 0.5f);
                lit = clamp_f(lit, 0.0f, 1.0f);

                float fr = lerp_f(4.0f, 16.0f, lit);
                float fg = lerp_f(30.0f, 92.0f, lit);
                float fb_c = lerp_f(42.0f, 98.0f, lit);

                fr = lerp_f(fr, 165.0f, tier_snow);
                fg = lerp_f(fg, 210.0f, tier_snow);
                fb_c = lerp_f(fb_c, 235.0f, tier_snow);

                int r = (int)lerp_f((float)fog_r, fr, fog);
                int g = (int)lerp_f((float)fog_g, fg, fog);
                int b = (int)lerp_f((float)fog_b, fb_c, fog);
                put_px(x, y, r, g, b);
            }
        }
    }
}

/* --- Procedural coastal palm tree (Coast biome, left side) --- */

static void draw_palm(int base_x, int base_y, int height, float fog, int fog_r, int fog_g, int fog_b) {
    if (height < 6) return;
    if (base_x < -45 || base_x >= W + 45) return;

    int top_x = base_x;
    int top_y = base_y - height;

    for (int i = 0; i <= height; i++) {
        float u = (float)i / (float)height;
        int tx = base_x + (int)(u * u * (float)height * 0.16f);
        int ty = base_y - i;
        int tw = (u < 0.35f) ? (height / 24 + 1) : (height / 36);
        if (i == height) top_x = tx;

        int ring = (i & 2) ? 10 : 0;
        int r = (int)lerp_f((float)fog_r, (float)(38 + ring), fog);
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

            put_px(px, py, r, g, b);
            put_px(px, py + 1, r, g, b);
            if (u > 0.25f && u < 0.85f && height > 20) {
                put_px(px, py + 2, r / 2, g / 2, b / 2);
            }
        }
    }
}

/* --- Flying birds in the upper sky --- */

static void draw_birds(float t, float birds_vis) {
    if (birds_vis <= 0.01f) return;

    for (int i = 0; i < NUM_BIRDS; i++) {
        uint32_t id = (uint32_t)(i + 17) * 5u;
        float speed = 10.0f + hash_f(id) * 14.0f;
        float start_x = hash_f(id + 1u) * (float)(W + 80);
        float base_y = 18.0f + hash_f(id + 2u) * 44.0f;
        float phase = hash_f(id + 3u) * 6.283185f;
        int span = (i % 3 == 0) ? 5 : 4;

        float raw_x = start_x + t * speed;
        float bx = raw_x - (float)(W + 80) * (float)floor_i(raw_x / (float)(W + 80)) - 40.0f;
        float by = base_y + fast_sin(t * 0.9f + phase) * 3.5f;

        float flap = fast_sin(t * 5.0f + phase);
        int cx = (int)bx;
        int cy = (int)by;

        blend_alpha(cx, cy, 10, 26, 48, 0.85f * birds_vis);
        blend_alpha(cx + 1, cy, 10, 26, 48, 0.85f * birds_vis);

        for (int w = 1; w <= span; w++) {
            float wf = (float)w / (float)span;
            int wy = (int)(flap * (float)span * 0.65f * wf - wf * 1.4f);
            blend_alpha(cx - w, cy + wy, 12, 34, 58, 0.85f * birds_vis);
            blend_alpha(cx + 1 + w, cy + wy, 12, 34, 58, 0.85f * birds_vis);
            if (w == 2) {
                blend_alpha(cx - w, cy + wy + 1, 70, 195, 235, 0.35f * birds_vis);
                blend_alpha(cx + 1 + w, cy + wy + 1, 70, 195, 235, 0.35f * birds_vis);
            }
        }
    }
}

/* --- Gentle drifting alpine snow (Alpine biome) --- */

static void draw_snow(float t, float w_alp) {
    if (w_alp <= 0.01f) return;

    for (int i = 0; i < NUM_SNOW; i++) {
        uint32_t id = (uint32_t)(i + 53) * 7u;
        float x0 = hash_f(id) * (float)W;
        float y0 = hash_f(id + 1u) * (float)H;
        float spd = 18.0f + hash_f(id + 2u) * 26.0f;
        float drift = fast_sin(t * 1.2f + hash_f(id + 3u) * 6.283f) * 14.0f;

        float raw_x = x0 + drift - t * 12.0f;
        float raw_y = y0 + t * spd;
        int sx = (int)(raw_x - (float)W * (float)floor_i(raw_x / (float)W));
        int sy = (int)(raw_y - (float)H * (float)floor_i(raw_y / (float)H));

        float a = (0.40f + 0.35f * hash_f(id + 4u)) * w_alp;
        blend_alpha(sx, sy, 210, 240, 255, a);
    }
}

/* --- Retro-futuristic flying hover-glider (rear 3rd-person view) --- */

static void draw_vehicle(float t, float enter, float curve) {
    if (enter <= 0.001f) return;

    float bob = fast_sin(t * 2.5f) * 2.2f;
    float cx_f = (float)(W / 2) + curve * 15.0f + fast_sin(t * 0.85f) * 5.0f;
    float cy_f = lerp_f((float)(H + 24), 148.0f, enter) + bob;

    int cx = (int)cx_f;
    int cy = (int)cy_f;
    float bank = curve * 0.24f;

    /* 1. Soft ground shadow underneath the craft */
    int shadow_y = (int)lerp_f((float)(H + 28), 167.0f, enter);
    int shadow_w = (int)(17.0f - bob * 0.5f);
    for (int dy = -2; dy <= 2; dy++) {
        int row_w = shadow_w - (dy < 0 ? -dy : dy) * 4;
        for (int dx = -row_w; dx <= row_w; dx++) {
            blend_alpha(cx + dx, shadow_y + dy, 0, 4, 14, 0.36f * enter);
        }
    }

    /* 2. Soft aerodynamic wingtip contrails curving with flight path */
    for (int side = -1; side <= 1; side += 2) {
        float tip_x = cx_f + (float)(side * 19);
        float tip_y = cy_f + 4.5f + (float)(side * 19) * bank;

        for (int s = 1; s <= 15; s++) {
            float u = (float)s / 15.0f;
            float fade = (1.0f - u) * (1.0f - u) * 0.34f * enter;
            int px = (int)(tip_x - curve * u * u * 7.5f + (float)side * u * 2.5f);
            int py = (int)(tip_y + (float)s * 0.85f);
            blend_alpha(px, py, 160, 232, 255, fade);
            if (s < 8) {
                blend_alpha(px - side, py, 120, 210, 250, fade * 0.55f);
            }
        }
    }

    /* 3. Swept delta wings with gentle banking tilt */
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

    /* 4. Central fuselage body */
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

    /* 5. Glossy cockpit canopy */
    for (int dy = -4; dy <= -1; dy++) {
        int hw = (dy == -4) ? 2 : 3;
        for (int dx = -hw; dx <= hw; dx++) {
            int r = 10, g = 32, b = 66;
            if (dx == -1 && dy <= -2) { r = 110; g = 230; b = 255; }
            put_px(cx + dx, cy + dy, r, g, b);
        }
    }

    /* 6. Twin rear ion thrusters with steady glow */
    float pulse = 0.88f + 0.12f * fast_sin(t * 7.5f);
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

/* --- Main continuous multi-biome journey renderer --- */

static void render_journey(float t) {
    float ship_enter  = smoothstep(0.0f, 2.6f, t);
    float world_vis   = smoothstep(0.0f, 7.5f, t);
    float tree_growth = smoothstep(1.0f, 6.5f, t);
    float birds_vis   = smoothstep(2.5f, 5.5f, t);

    float w_val, w_coast, w_alp;
    get_biomes(t, &w_val, &w_coast, &w_alp);

    float curve = world_vis * (fast_sin(t * 0.24f) * 1.0f + fast_sin(t * 0.11f + 1.1f) * 0.55f);
    float curve_drift = world_vis * fast_sin(t * 0.11f) * 2.4f;
    float sun_x = 236.0f - curve_drift * 5.0f;

    int fog_r = (int)(w_val * 8.0f  + w_coast * 54.0f + w_alp * 14.0f);
    int fog_g = (int)(w_val * 46.0f + w_coast * 34.0f + w_alp * 52.0f);
    int fog_b = (int)(w_val * 76.0f + w_coast * 68.0f + w_alp * 86.0f);

    /* 1. Sky gradient + Amiga Copperbars */
    float bar_y[4];
    bar_y[0] = 34.0f + fast_sin(t * 0.95f) * 20.0f;
    bar_y[1] = 46.0f + fast_sin(t * 0.95f + 0.9f) * 22.0f;
    bar_y[2] = 58.0f + fast_sin(t * 0.95f + 1.8f) * 20.0f;
    bar_y[3] = 70.0f + fast_sin(t * 0.65f + 2.7f) * 16.0f;

    static const int bar_col[4][3] = {
        {  10,  75, 220 },
        {   0, 175, 255 },
        {  90, 235, 255 },
        {  35,  95, 200 }
    };

    float copper_strength = lerp_f(1.0f, 0.34f * w_val + 0.12f * w_coast + 0.08f * w_alp, world_vis);

    for (int y = 0; y <= HORIZON; y++) {
        float ny = (float)y / (float)HORIZON;
        float ny2 = ny * ny;

        float sky_r = w_val * (4.0f + ny2 * 26.0f)
                    + w_coast * (14.0f + ny2 * 96.0f)
                    + w_alp * (2.0f + ny2 * 14.0f);
        float sky_g = w_val * (14.0f + ny2 * 88.0f)
                    + w_coast * (12.0f + ny2 * 48.0f)
                    + w_alp * (10.0f + ny2 * 52.0f);
        float sky_b = w_val * (34.0f + ny * 108.0f)
                    + w_coast * (46.0f + ny * 68.0f)
                    + w_alp * (28.0f + ny * 86.0f);

        int sr = (int)lerp_f(2.0f + ny2 * 10.0f, sky_r, world_vis);
        int sg = (int)lerp_f(8.0f + ny2 * 52.0f, sky_g, world_vis);
        int sb = (int)lerp_f(24.0f + ny * 96.0f, sky_b, world_vis);

        int dist_h = HORIZON - y;
        if (dist_h < 18) {
            float hg = 1.0f - (float)dist_h / 18.0f;
            hg = hg * hg * hg;
            float hr = w_val * 54.0f + w_coast * 165.0f + w_alp * 48.0f;
            float hgg = w_val * 175.0f + w_coast * 88.0f + w_alp * 165.0f;
            float hb = w_val * 195.0f + w_coast * 76.0f + w_alp * 210.0f;
            sr += (int)(hg * lerp_f(42.0f, hr, world_vis));
            sg += (int)(hg * lerp_f(175.0f, hgg, world_vis));
            sb += (int)(hg * lerp_f(215.0f, hb, world_vis));
        }

        if (copper_strength > 0.02f) {
            for (int b = 0; b < 4; b++) {
                float dy = (float)y - bar_y[b];
                if (dy < 0.0f) dy = -dy;
                const float half_h = 10.5f;
                if (dy < half_h) {
                    float k = 1.0f - (dy / half_h);
                    float body = k * k * copper_strength;
                    float spec = body * k * k;
                    sr += (int)((float)bar_col[b][0] * body + 95.0f * spec);
                    sg += (int)((float)bar_col[b][1] * body + 120.0f * spec);
                    sb += (int)((float)bar_col[b][2] * body + 130.0f * spec);
                }
            }
        }

        int scan = (y & 1) ? 7 : 8;
        for (int x = 0; x < W; x++) {
            int d = BAYER[y & 3][x & 3];
            fb[y * W + x] = rgba(((sr + d) * scan) >> 3,
                                 ((sg + d) * scan) >> 3,
                                 ((sb + d) * scan) >> 3);
        }
    }

    /* 2. 3D starfield + occasional shooting stars */
    float star_vis = lerp_f(1.0f, 0.55f * w_val + 0.18f * w_coast + 0.85f * w_alp, world_vis);
    for (int i = 0; i < NUM_STARS; i++) {
        uint32_t id = (uint32_t)(i + 1) * 3u;
        float sx0 = (hash_f(id) - 0.5f) * 2.4f;
        float sy0 = (hash_f(id + 1u) - 0.5f) * 1.4f;
        float z0  = hash_f(id + 2u);

        float speed = 0.20f + (float)(i & 3) * 0.05f;
        float pz = z0 - t * speed;
        pz -= (float)floor_i(pz);
        pz += 0.03f;

        float bright = (1.03f - pz);
        bright = bright * bright * star_vis;

        for (int s = 0; s < 3; s++) {
            float tz = pz + (float)s * 0.016f;
            int px = (int)((float)(W / 2) + (sx0 / tz) * 95.0f);
            int py = (int)((float)(HORIZON - 16) + (sy0 / tz) * 65.0f);
            if (py >= HORIZON) continue;

            float fade = (s == 0) ? 1.0f : (s == 1 ? 0.48f : 0.20f);
            blend_add(px, py,
                      (int)(150.0f * bright * fade),
                      (int)(215.0f * bright * fade),
                      (int)(245.0f * bright * fade));
        }
    }

    draw_shooting_stars(t, (w_val * 0.75f + w_alp * 1.0f) * world_vis);

    /* 3. Sky features: Aurora curtains, Sunset disk, Stratified clouds */
    draw_aurora(t, w_alp);
    draw_sunset_sun(w_coast, curve_drift);
    draw_clouds(t, world_vis, w_val, w_coast, w_alp, curve_drift);

    /* 4. Parallax mountain silhouettes */
    draw_mountains(world_vis, w_val, w_coast, w_alp, curve_drift);

    /* 5. Flying birds */
    draw_birds(t, birds_vis * (1.0f - w_alp * 0.85f));

    /* 6. Curving perspective ground: cyber grid -> Valley / Coast Ocean / Alpine Snow */
    float sway = fast_sin(t * 0.4f) * 1.4f * (1.0f - world_vis);
    float travel = t * TRAVEL_SPEED;
    float ground_h = (float)(H - HORIZON);

    for (int y = HORIZON + 1; y < H; y++) {
        float dy = (float)(y - HORIZON);
        float norm_y = dy / ground_h;
        float inv_y = 1.0f - norm_y;
        float depth = 26.0f / dy;
        float fog = 1.0f / (1.0f + depth * depth * 0.015f);
        float hglow = 1.0f / (1.0f + dy * 0.20f);

        float road_cx = (float)(W / 2) + curve * inv_y * inv_y * 56.0f;

        float gz = depth + travel;
        float fz = gz - (float)floor_i(gz);
        int z_line = (fz < 0.08f || fz > 0.92f);
        int cz = floor_i(gz);
        int band = (floor_i(gz * 0.65f) & 1);

        float wave_row = fast_sin(depth * 2.4f - t * 2.2f);

        int scan = (y & 1) ? 7 : 8;
        for (int x = 0; x < W; x++) {
            float wx = ((float)x - road_cx) * depth * 0.042f + sway;
            float fx = wx - (float)floor_i(wx);
            int x_line = (fx < 0.075f || fx > 0.925f);
            int cx = floor_i(wx);

            int checker = ((cx + cz) & 1);
            float cr = checker ? 3.0f : 1.0f;
            float cg = checker ? 18.0f : 11.0f;
            float cb = checker ? 46.0f : 30.0f;
            if (x_line || z_line) {
                cr += 20.0f * fog;
                cg += 165.0f * fog;
                cb += 225.0f * fog;
            }

            float awx = wx < 0.0f ? -wx : wx;
            float sr, sg, sb;

            if (awx < 1.15f) {
                float r_val_r = band ? 10.0f : 8.0f;
                float r_val_g = band ? 24.0f : 20.0f;
                float r_val_b = band ? 44.0f : 38.0f;

                float r_cst_r = band ? 24.0f : 20.0f;
                float r_cst_g = band ? 20.0f : 17.0f;
                float r_cst_b = band ? 38.0f : 33.0f;

                float r_alp_r = band ? 26.0f : 22.0f;
                float r_alp_g = band ? 42.0f : 36.0f;
                float r_alp_b = band ? 64.0f : 56.0f;

                sr = w_val * r_val_r + w_coast * r_cst_r + w_alp * r_alp_r;
                sg = w_val * r_val_g + w_coast * r_cst_g + w_alp * r_alp_g;
                sb = w_val * r_val_b + w_coast * r_cst_b + w_alp * r_alp_b;

                if (awx > 1.02f) {
                    sr += (w_val * 24.0f + w_coast * 185.0f + w_alp * 95.0f) * fog;
                    sg += (w_val * 155.0f + w_coast * 115.0f + w_alp * 215.0f) * fog;
                    sb += (w_val * 195.0f + w_coast * 95.0f + w_alp * 245.0f) * fog;
                } else if (awx < 0.055f && band) {
                    sr += (w_val * 18.0f + w_coast * 140.0f + w_alp * 70.0f) * fog;
                    sg += (w_val * 110.0f + w_coast * 90.0f + w_alp * 165.0f) * fog;
                    sb += (w_val * 150.0f + w_coast * 80.0f + w_alp * 200.0f) * fog;
                }
            } else {
                float vr = band ? 5.0f : 3.0f;
                float vg = band ? 34.0f : 26.0f;
                float vb = band ? 42.0f : 36.0f;

                float csr, csg, csb;
                if (wx < 0.0f) {
                    csr = band ? 38.0f : 30.0f;
                    csg = band ? 28.0f : 22.0f;
                    csb = band ? 42.0f : 34.0f;
                } else if (wx < 1.38f) {
                    float foam = 0.6f + 0.4f * wave_row;
                    csr = 65.0f + foam * 55.0f;
                    csg = 75.0f + foam * 65.0f;
                    csb = 95.0f + foam * 65.0f;
                } else {
                    float rip = fast_sin(wx * 1.9f + depth * 2.1f - t * 2.4f);
                    float sun_dx = ((float)x - sun_x) + rip * 7.0f;
                    float sun_spec = 1.0f / (1.0f + sun_dx * sun_dx * (0.0022f + norm_y * 0.004f));
                    float sparkle = (rip > 0.35f) ? (rip - 0.35f) * 1.4f : 0.0f;

                    csr = 10.0f + sun_spec * (165.0f + sparkle * 65.0f);
                    csg = 22.0f + sun_spec * (85.0f + sparkle * 50.0f) + (rip * 0.5f + 0.5f) * 8.0f;
                    csb = 54.0f + sun_spec * 45.0f + (rip * 0.5f + 0.5f) * 18.0f;
                }

                float ar = band ? 95.0f : 80.0f;
                float ag = band ? 132.0f : 114.0f;
                float ab = band ? 164.0f : 146.0f;

                sr = w_val * vr + w_coast * csr + w_alp * ar;
                sg = w_val * vg + w_coast * csg + w_alp * ag;
                sb = w_val * vb + w_coast * csb + w_alp * ab;
            }

            float hgr = w_val * 22.0f + w_coast * 85.0f + w_alp * 32.0f;
            float hgg = w_val * 95.0f + w_coast * 46.0f + w_alp * 95.0f;
            float hgb = w_val * 145.0f + w_coast * 54.0f + w_alp * 145.0f;

            int br = (int)lerp_f(cr, sr, world_vis) + (int)(hglow * hgr);
            int bg = (int)lerp_f(cg, sg, world_vis) + (int)(hglow * hgg);
            int bb = (int)lerp_f(cb, sb, world_vis) + (int)(hglow * hgb);

            int d = BAYER[y & 3][x & 3] >> 1;
            fb[y * W + x] = rgba(((br + d) * scan) >> 3,
                                 ((bg + d) * scan) >> 3,
                                 ((bb + d) * scan) >> 3);
        }
    }

    /* 7. Roadside trees (sorted back-to-front; type locked at row birth time) */
    if (tree_growth > 0.01f) {
        const float spacing = 1.65f;
        int base_row = floor_i(travel / spacing);

        for (int i = NUM_TREE_ROWS - 1; i >= 0; i--) {
            int row_id = base_row + i;
            float z = (float)row_id * spacing - travel + 0.75f;
            if (z < 0.55f) continue;

            float dy = 26.0f / z;
            int sy = HORIZON + (int)dy;
            if (sy <= HORIZON + 1 || sy >= H + 24) continue;

            float norm_y = clamp_f(dy / ground_h, 0.0f, 1.0f);
            float inv_y = 1.0f - norm_y;
            float road_cx = (float)(W / 2) + curve * inv_y * inv_y * 56.0f;
            float fog = 1.0f / (1.0f + z * z * 0.015f);

            float row_t = (float)row_id * (spacing / TRAVEL_SPEED);
            float rv, rc, ra;
            get_biomes(row_t, &rv, &rc, &ra);

            for (int side = -1; side <= 1; side += 2) {
                if (side > 0 && rc > 0.35f) continue;

                uint32_t seed = (uint32_t)(row_id * 7 + (side < 0 ? 1 : 3));
                if ((hash_u32(seed) & 7u) == 0u) continue;

                float lateral = 1.55f + hash_f(seed + 1u) * 1.45f;
                float size_var = 0.80f + hash_f(seed + 2u) * 0.45f;

                int sx = (int)(road_cx + (float)side * lateral * dy * 0.91575f);
                int tree_h = (int)(tree_growth * size_var * (54.0f / (z * 0.42f + 0.55f)));

                if (rc > 0.5f) {
                    draw_palm(sx, sy, tree_h, fog, fog_r, fog_g, fog_b);
                } else {
                    draw_pine(sx, sy, tree_h, fog, side, ra, fog_r, fog_g, fog_b);
                }
            }
        }
    }

    /* 8. Gentle alpine snowfall */
    draw_snow(t, w_alp);

    /* 9. Flying hover-glider with wingtip contrails */
    draw_vehicle(t, ship_enter, curve);
}

/* --- Exported WebAssembly entry points --- */

uint32_t* get_fb(void) {
    return fb;
}

void render(float t) {
    render_journey(t);
}