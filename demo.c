#include <stdint.h>

#define W 320
#define H 180

/* Framebuffer RGBA in memoria lineare (0xAABBGGRR in little-endian) */
static uint32_t fb[W * H];

/* Approssimazione seno O(1) deterministica (nessuna libm richiesta) */
static float fast_sin(float x) {
    const float TWO_PI = 6.28318530f;
    const float INV_TWO_PI = 0.159154943f;
    x -= TWO_PI * (float)((int)(x * INV_TWO_PI + (x >= 0.0f ? 0.5f : -0.5f)));
    float ax = x < 0.0f ? -x : x;
    float y = (1.27323954f * x) - (0.405284735f * x * ax);
    float ay = y < 0.0f ? -y : y;
    return 0.225f * (y * ay - y) + y;
}

static inline uint32_t rgba(uint8_t r, uint8_t g, uint8_t b) {
    return (0xFFu << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
}

uint32_t* get_fb(void) {
    return fb;
}

void render(float t) {
    for (int y = 0; y < H; y++) {
        float ny = (float)y / (float)H;
        for (int x = 0; x < W; x++) {
            float nx = (float)x / (float)W;

            float v = fast_sin(nx * 6.0f + t)
                    + fast_sin(ny * 5.0f - t * 0.8f)
                    + fast_sin((nx + ny) * 4.0f + t * 0.5f);
            float lum = (v + 3.0f) / 6.0f;

            uint8_t r = (uint8_t)(lum * lum * 20.0f);
            uint8_t g = (uint8_t)(12.0f + lum * 175.0f);
            uint8_t b = (uint8_t)(45.0f + lum * 210.0f);

            fb[y * W + x] = rgba(r, g, b);
        }
    }
}