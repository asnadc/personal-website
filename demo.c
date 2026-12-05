#include <stdint.h>
#include <stddef.h>

#define W 320
#define H 180
#define HORIZON 104
#define NUM_STARS 160
#define NUM_TREE_ROWS 14
#define NUM_BIRDS 7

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

/* --- Parallax mountain silhouettes --- */

static void draw_mountains(float t, float valley, float curve_drift) {
    if (valley <= 0.001f) return;

    /* Far ridge (slow parallax) and near ridge (faster parallax) */
    for (int x = 0; x < W; x++) {
        float fx = (float)x * 0.022f + curve_drift * 0.45f;
        float h_far = 9.0f
                    + fast_sin(fx * 1.1f) * 6.0f
                    + fast_sin(fx * 2.7f + 1.3f) * 3.5f
                    + fast_sin(fx * 5.3f + 0.4f) * 1.5f;
        if (h_far < 2.0f) h_far = 2.0f;
        int top_far = HORIZON - (int)(h_far * valley);

        for (int y = top_far; y <= HORIZON; y++) {
            float k = (float)(y - top_far) / (h_far * valley + 1.0f);
            int r = (int)(4.0f + k * 6.0f);
            int g = (int)(26.0f + k * 24.0f);
            int b = (int)(54.0f + k * 36.0f);
            put_px(x, y, r, g, b);
        }

        float nx = (float)x * 0.036f + curve_drift * 0.95f + 2.1f;
        float h_near = 5.5f
                     + fast_sin(nx * 1.3f) * 4.2f
                     + fast_sin(nx * 3.1f + 2.0f) * 2.2f;
        if (h_near < 1.5f) h_near = 1.5f;
        int top_near = HORIZON - (int)(h_near * valley);

        for (int y = top_near; y <= HORIZON; y++) {
            float k = (float)(y - top_near) / (h_near * valley + 1.0f);
            int r = (int)(3.0f + k * 4.0f);
            int g = (int)(18.0f + k * 14.0f);
            int b = (int)(34.0f + k * 22.0f);
            put_px(x, y, r, g, b);
        }
    }
    (void)t;
}

/* --- Procedural pixel-art pine tree --- */

static void draw_tree(int base_x, int base_y, int height, float fog, int side) {
    if (height < 4) return;
    if (base_x < -40 || base_x >= W + 40) return;

    /* Trunk */
    int trunk_h = height / 5;
    if (trunk_h < 2) trunk_h = 2;
    int trunk_w = height / 14;
    if (trunk_w < 1) trunk_w = 1;

    int fog_r = 8, fog_g = 46, fog_b = 76;
    int tr = (int)lerp_f((float)fog_r, 24.0f, fog);
    int tg = (int)lerp_f((float)fog_g, 20.0f, fog);
    int tb = (int)lerp_f((float)fog_b, 26.0f, fog);

    for (int y = base_y - trunk_h; y <= base_y; y++) {
        draw_hline(base_x - trunk_w, base_x + trunk_w, y, tr, tg, tb);
    }

    /* Three overlapping pine foliage tiers */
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

            for (int x = x_start; x <= x_end; x++) {
                if (x < 0 || x >= W) continue;
                /* Subtle rim light facing the center path */
                float nx = (half_w > 0) ? (float)(x - base_x) / (float)half_w : 0.0f;
                float lit = (side < 0) ? (nx * 0.5f + 0.5f) : (-nx * 0.5f + 0.5f);
                lit = clamp_f(lit, 0.0f, 1.0f);

                int fr = (int)lerp_f(4.0f, 16.0f, lit);
                int fg = (int)lerp_f(30.0f, 92.0f, lit);
                int fb_c = (int)lerp_f(42.0f, 98.0f, lit);

                /* Blend with distance fog */
                int r = (int)lerp_f((float)fog_r, (float)fr, fog);
                int g = (int)lerp_f((float)fog_g, (float)fg, fog);
                int b = (int)lerp_f((float)fog_b, (float)fb_c, fog);
                put_px(x, y, r, g, b);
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

        /* Seamless wrap across the sky */
        float raw_x = start_x + t * speed;
        float bx = raw_x - (float)(W + 80) * (float)floor_i(raw_x / (float)(W + 80)) - 40.0f;
        float by = base_y + fast_sin(t * 0.9f + phase) * 3.5f;

        /* Smooth wingbeat */
        float flap = fast_sin(t * 5.0f + phase);
        int cx = (int)bx;
        int cy = (int)by;

        /* Body */
        blend_alpha(cx, cy, 10, 26, 48, 0.85f * birds_vis);
        blend_alpha(cx + 1, cy, 10, 26, 48, 0.85f * birds_vis);

        /* Left and right animated wings */
        for (int w = 1; w <= span; w++) {
            float wf = (float)w / (float)span;
            int wy = (int)(flap * (float)span * 0.65f * wf - wf * 1.4f);
            blend_alpha(cx - w, cy + wy, 12, 34, 58, 0.85f * birds_vis);
            blend_alpha(cx + 1 + w, cy + wy, 12, 34, 58, 0.85f * birds_vis);
            /* Subtle cyan underside rim reflection */
            if (w == 2) {
                blend_alpha(cx - w, cy + wy + 1, 70, 195, 235, 0.35f * birds_vis);
                blend_alpha(cx + 1 + w, cy + wy + 1, 70, 195, 235, 0.35f * birds_vis);
            }
        }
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

    /* 2. Swept delta wings with gentle banking tilt */
    for (int dx = -20; dx <= 20; dx++) {
        int adx = dx < 0 ? -dx : dx;
        int tilt_y = (int)((float)dx * bank);
        int wy_top = cy - 1 + (adx / 5) + tilt_y;
        int wy_bot = cy + 3 + (adx / 8) + tilt_y;

        for (int y = wy_top; y <= wy_bot; y++) {
            int r = 24, g = 52, b = 88;
            if (y == wy_top) {
                /* Bright metallic top highlight */
                r = 120; g = 215; b = 250;
            } else if (y == wy_bot) {
                /* Darker underwing */
                r = 12; g = 26; b = 52;
            }
            /* Cyan wingtip accents */
            if (adx >= 17) {
                r = 40; g = 225; b = 255;
            }
            put_px(cx + dx, y, r, g, b);
        }
    }

    /* 3. Central fuselage body */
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

    /* 4. Glossy cockpit canopy */
    for (int dy = -4; dy <= -1; dy++) {
        int hw = (dy == -4) ? 2 : 3;
        for (int dx = -hw; dx <= hw; dx++) {
            int r = 10, g = 32, b = 66;
            if (dx == -1 && dy <= -2) { r = 110; g = 230; b = 255; }
            put_px(cx + dx, cy + dy, r, g, b);
        }
    }

    /* 5. Twin rear ion thrusters with smooth, steady glow */
    float pulse = 0.88f + 0.12f * fast_sin(t * 7.5f);
    for (int side = -1; side <= 1; side += 2) {
        int tx = cx + side * 4;
        int ty = cy + 3 + (int)((float)(side * 4) * bank);

        /* Engine nozzle core */
        put_px(tx, ty, 200, 248, 255);
        put_px(tx + side, ty, 90, 220, 255);

        /* Soft additive thruster aura */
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

/* --- Main continuous journey renderer --- */

static void render_journey(float t) {
    /* Timeline phases starting immediately from departure */
    float ship_enter  = smoothstep(0.0f, 2.6f, t);
    float valley      = smoothstep(0.0f, 9.5f, t);
    float tree_growth = smoothstep(1.0f, 8.0f, t);
    float birds_vis   = smoothstep(3.0f, 6.5f, t);

    /* Gentle curving path once the journey begins */
    float curve = valley * (fast_sin(t * 0.26f) * 1.05f + fast_sin(t * 0.12f + 1.1f) * 0.55f);
    float curve_drift = valley * fast_sin(t * 0.12f) * 2.4f;

    /* 1. Sky gradient + Amiga Copperbars (softening gracefully into twilight) */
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

    float copper_strength = lerp_f(1.0f, 0.38f, valley);

    for (int y = 0; y <= HORIZON; y++) {
        float ny = (float)y / (float)HORIZON;

        /* Cyber night sky -> scenic twilight teal-blue sky */
        float sr_f = lerp_f(2.0f + ny * ny * 10.0f,  4.0f + ny * ny * 26.0f, valley);
        float sg_f = lerp_f(8.0f + ny * ny * 52.0f, 14.0f + ny * ny * 88.0f, valley);
        float sb_f = lerp_f(24.0f + ny * 96.0f,     34.0f + ny * 108.0f,     valley);

        int sr = (int)sr_f;
        int sg = (int)sg_f;
        int sb = (int)sb_f;

        /* Horizon atmospheric glow */
        int dist_h = HORIZON - y;
        if (dist_h < 18) {
            float hg = 1.0f - (float)dist_h / 18.0f;
            hg = hg * hg * hg;
            sr += (int)(hg * lerp_f(42.0f, 58.0f, valley));
            sg += (int)(hg * lerp_f(175.0f, 185.0f, valley));
            sb += (int)(hg * lerp_f(215.0f, 200.0f, valley));
        }

        /* Metallic Copperbars */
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

        int scan = (y & 1) ? 7 : 8;
        for (int x = 0; x < W; x++) {
            int d = BAYER[y & 3][x & 3];
            fb[y * W + x] = rgba(((sr + d) * scan) >> 3,
                                 ((sg + d) * scan) >> 3,
                                 ((sb + d) * scan) >> 3);
        }
    }

    /* 2. 3D starfield (fades gently as twilight valley deepens) */
    float star_vis = lerp_f(1.0f, 0.55f, valley);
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

    /* 3. Distant parallax mountains on the horizon */
    draw_mountains(t, valley, curve_drift);

    /* 4. Flying birds gliding across the upper sky */
    draw_birds(t, birds_vis);

    /* 5. Curving perspective ground: cyber grid -> scenic valley road */
    float sway = fast_sin(t * 0.4f) * 1.4f * (1.0f - valley);
    float travel = t * 3.8f;
    float ground_h = (float)(H - HORIZON);

    for (int y = HORIZON + 1; y < H; y++) {
        float dy = (float)(y - HORIZON);
        float norm_y = dy / ground_h;
        float inv_y = 1.0f - norm_y;
        float depth = 26.0f / dy;
        float fog = 1.0f / (1.0f + depth * depth * 0.015f);
        float hglow = 1.0f / (1.0f + dy * 0.20f);

        /* Scanline curve offset (zero at bottom, curved toward horizon) */
        float road_cx = (float)(W / 2) + curve * inv_y * inv_y * 56.0f;

        float gz = depth + travel;
        float fz = gz - (float)floor_i(gz);
        int z_line = (fz < 0.08f || fz > 0.92f);
        int cz = floor_i(gz);
        int band = (floor_i(gz * 0.65f) & 1);

        int scan = (y & 1) ? 7 : 8;
        for (int x = 0; x < W; x++) {
            float wx = ((float)x - road_cx) * depth * 0.042f + sway;
            float fx = wx - (float)floor_i(wx);
            int x_line = (fx < 0.075f || fx > 0.925f);
            int cx = floor_i(wx);

            /* Cyber grid color */
            int checker = ((cx + cz) & 1);
            float cr = checker ? 3.0f : 1.0f;
            float cg = checker ? 18.0f : 11.0f;
            float cb = checker ? 46.0f : 30.0f;
            if (x_line || z_line) {
                cr += 20.0f * fog;
                cg += 165.0f * fog;
                cb += 225.0f * fog;
            }

            /* Valley meadow + curved path color */
            float awx = wx < 0.0f ? -wx : wx;
            float vr, vg, vb;
            if (awx < 1.15f) {
                /* Smooth twilight road surface */
                vr = band ? 10.0f : 8.0f;
                vg = band ? 24.0f : 20.0f;
                vb = band ? 44.0f : 38.0f;
                /* Soft glowing road borders */
                if (awx > 1.02f) {
                    vr += 24.0f * fog;
                    vg += 155.0f * fog;
                    vb += 195.0f * fog;
                } else if (awx < 0.055f && band) {
                    /* Subtle dashed center guide */
                    vr += 18.0f * fog;
                    vg += 110.0f * fog;
                    vb += 150.0f * fog;
                }
            } else {
                /* Lush twilight valley grass with gentle depth bands */
                vr = band ? 5.0f : 3.0f;
                vg = band ? 34.0f : 26.0f;
                vb = band ? 42.0f : 36.0f;
            }

            /* Smoothly morph cyber ground into scenic valley */
            int br = (int)lerp_f(cr, vr, valley) + (int)(hglow * 22.0f);
            int bg = (int)lerp_f(cg, vg, valley) + (int)(hglow * 95.0f);
            int bb = (int)lerp_f(cb, vb, valley) + (int)(hglow * 145.0f);

            int d = BAYER[y & 3][x & 3] >> 1;
            fb[y * W + x] = rgba(((br + d) * scan) >> 3,
                                 ((bg + d) * scan) >> 3,
                                 ((bb + d) * scan) >> 3);
        }
    }

    /* 6. Roadside procedural trees (sorted back-to-front) */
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

            for (int side = -1; side <= 1; side += 2) {
                uint32_t seed = (uint32_t)(row_id * 7 + (side < 0 ? 1 : 3));
                /* Occasional natural gaps in the treeline */
                if ((hash_u32(seed) & 7u) == 0u) continue;

                float lateral = 1.55f + hash_f(seed + 1u) * 1.45f;
                float size_var = 0.80f + hash_f(seed + 2u) * 0.45f;

                int sx = (int)(road_cx + (float)side * lateral * dy * 0.91575f);
                int tree_h = (int)(tree_growth * size_var * (54.0f / (z * 0.42f + 0.55f)));

                draw_tree(sx, sy, tree_h, fog, side);
            }
        }
    }

    /* 7. Flying hover-glider entering immediately */
    draw_vehicle(t, ship_enter, curve);
}

/* --- Exported WebAssembly entry points --- */

uint32_t* get_fb(void) {
    return fb;
}

void render(float t) {
    render_journey(t);
}