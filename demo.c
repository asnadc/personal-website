#include <stdint.h>

#define W 320
#define H 180
#define HORIZON 106
#define NUM_STARS 180

static uint32_t fb[W * H];

/* Matrice Bayer 4x4 per dithering ordinato stile Amiga OCS/ECS (12-bit vibe) */
static const int8_t BAYER[4][4] = {
    { -8,  0, -6,  2 },
    {  4, -4,  6, -2 },
    { -5,  3, -7,  1 },
    {  7, -1,  5, -3 }
};

/* --- Utility matematiche freestanding (zero libm) --- */

static inline int floor_i(float x) {
    int i = (int)x;
    return (x < (float)i) ? (i - 1) : i;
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

/* Somma additiva sul framebuffer per bagliori e stelle */
static inline void blend_add(int x, int y, int ar, int ag, int ab) {
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    uint32_t p = fb[y * W + x];
    int r = (int)(p & 0xFFu) + ar;
    int g = (int)((p >> 8) & 0xFFu) + ag;
    int b = (int)((p >> 16) & 0xFFu) + ab;
    fb[y * W + x] = rgba(r, g, b);
}

/* --- ATTO I: Departure (Copperbars + Horizon Grid + Warp Starfield) --- */

static void render_act1(float t) {
    /* Posizioni verticali delle 4 Copperbars Amiga */
    float bar_y[4];
    bar_y[0] = 36.0f + fast_sin(t * 1.15f) * 24.0f;
    bar_y[1] = 48.0f + fast_sin(t * 1.15f + 0.9f) * 26.0f;
    bar_y[2] = 60.0f + fast_sin(t * 1.15f + 1.8f) * 24.0f;
    bar_y[3] = 72.0f + fast_sin(t * 0.75f + 2.7f) * 18.0f;

    /* Palette metallica delle 4 barre (R, G, B) */
    const int bar_col[4][3] = {
        {  10,  75, 220 }, /* blu elettrico */
        {   0, 175, 255 }, /* ciano asnadc */
        {  90, 235, 255 }, /* ghiaccio brillante */
        {  35,  95, 200 }  /* cobalto profondo */
    };

    /* 1. Cielo con gradiente Copper + Copperbars + Orizzonte */
    for (int y = 0; y <= HORIZON; y++) {
        float ny = (float)y / (float)HORIZON;

        /* Gradiente base del cielo */
        int sr = (int)(2.0f + ny * ny * 10.0f);
        int sg = (int)(8.0f + ny * ny * 52.0f);
        int sb = (int)(24.0f + ny * 96.0f);

        /* Bagliore caldo vicino alla linea d'orizzonte */
        int dist_h = HORIZON - y;
        if (dist_h < 16) {
            float hg = 1.0f - (float)dist_h / 16.0f;
            hg = hg * hg * hg;
            sr += (int)(hg * 45.0f);
            sg += (int)(hg * 185.0f);
            sb += (int)(hg * 220.0f);
        }

        /* Sovrapposizione delle 4 Copperbars con riflesso speculare centrale */
        for (int b = 0; b < 4; b++) {
            float dy = (float)y - bar_y[b];
            if (dy < 0.0f) dy = -dy;
            const float half_h = 11.0f;
            if (dy < half_h) {
                float k = 1.0f - (dy / half_h);
                float body = k * k;
                float spec = body * body * body; /* riga bianca lucida al centro */
                sr += (int)(bar_col[b][0] * body + 110.0f * spec);
                sg += (int)(bar_col[b][1] * body + 135.0f * spec);
                sb += (int)(bar_col[b][2] * body + 145.0f * spec);
            }
        }

        int scan = (y & 1) ? 7 : 8;
        for (int x = 0; x < W; x++) {
            int d = BAYER[y & 3][x & 3];
            int r = ((sr + d) * scan) >> 3;
            int g = ((sg + d) * scan) >> 3;
            int b = ((sb + d) * scan) >> 3;
            fb[y * W + x] = rgba(r, g, b);
        }
    }

    /* 2. Pianura prospettica in movimento (Cyber-Horizon) */
    float sway = fast_sin(t * 0.4f) * 1.8f;
    float travel = t * 4.2f;

    for (int y = HORIZON + 1; y < H; y++) {
        float dy = (float)(y - HORIZON);
        float depth = 26.0f / dy;
        float fog = 1.0f / (1.0f + depth * depth * 0.016f);

        /* Riflesso del bagliore d'orizzonte sul pavimento */
        float hglow = 1.0f / (1.0f + dy * 0.22f);

        float gz = depth + travel;
        float fz = gz - (float)floor_i(gz);
        int z_line = (fz < 0.085f || fz > 0.915f);
        int cz = floor_i(gz);

        int scan = (y & 1) ? 7 : 8;
        for (int x = 0; x < W; x++) {
            float gx = ((float)x - (float)(W / 2)) * depth * 0.042f + sway;
            float fx = gx - (float)floor_i(gx);
            int x_line = (fx < 0.075f || fx > 0.925f);
            int cx = floor_i(gx);

            /* Scacchiera scura sottile + linee ciano luminose */
            int checker = ((cx + cz) & 1);
            int br = checker ? 3 : 1;
            int bg = checker ? 18 : 10;
            int bb = checker ? 48 : 30;

            if (x_line || z_line) {
                br += (int)(25.0f * fog);
                bg += (int)(185.0f * fog);
                bb += (int)(245.0f * fog);
            }

            br += (int)(hglow * 25.0f);
            bg += (int)(hglow * 110.0f);
            bb += (int)(hglow * 165.0f);

            int d = BAYER[y & 3][x & 3] >> 1;
            int r = ((br + d) * scan) >> 3;
            int g = ((bg + d) * scan) >> 3;
            int b = ((bb + d) * scan) >> 3;
            fb[y * W + x] = rgba(r, g, b);
        }
    }

    /* 3. Campo stellare 3D in parallasse con scie di velocità (solo nel cielo) */
    for (int i = 0; i < NUM_STARS; i++) {
        uint32_t id = (uint32_t)(i + 1) * 3u;
        float sx0 = (hash_f(id) - 0.5f) * 2.4f;
        float sy0 = (hash_f(id + 1u) - 0.5f) * 1.4f;
        float z0  = hash_f(id + 2u);

        /* Velocità differenziata per strati */
        float speed = 0.22f + (float)(i & 3) * 0.06f;
        float pz = z0 - t * speed;
        pz -= (float)floor_i(pz);
        pz += 0.03f; /* evita divisione per zero */

        float bright = (1.03f - pz);
        bright *= bright;

        /* Testa della stella + 2 punti di scia verso il punto di fuga */
        for (int s = 0; s < 3; s++) {
            float tz = pz + (float)s * 0.018f;
            int px = (int)((float)(W / 2) + (sx0 / tz) * 95.0f);
            int py = (int)((float)(HORIZON - 16) + (sy0 / tz) * 65.0f);
            if (py >= HORIZON) continue;

            float fade = (s == 0) ? 1.0f : (s == 1 ? 0.5f : 0.22f);
            int ar = (int)(160.0f * bright * fade);
            int ag = (int)(225.0f * bright * fade);
            int ab = (int)(255.0f * bright * fade);
            blend_add(px, py, ar, ag, ab);
        }
    }
}

/* --- Entry points esportati verso WebAssembly --- */

uint32_t* get_fb(void) {
    return fb;
}

void render(float t) {
    /* Regista degli atti: qui inseriremo la timeline e le transizioni */
    render_act1(t);
}