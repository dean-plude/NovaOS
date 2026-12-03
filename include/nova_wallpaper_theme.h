/* Geometry and colors of the existing NovaOS desktop backgrounds. */
#pragma once

#include "nova_wm_wallpaper.h"

/* Packed as Win32 COLORREF and NovaOS GdiColor (00BBGGRR). */
#define NOVA_WALLPAPER_RGB(r,g,b) ((uint32_t)(r) | ((uint32_t)(g) << 8) | ((uint32_t)(b) << 16))
#define NOVA_WALLPAPER_AURORA_SHADE NOVA_WALLPAPER_RGB(7, 11, 24)
enum { NOVA_WALLPAPER_AURORA_SHADE_OPACITY = 48 };

typedef struct {
    const char *name;
    uint32_t sky_top, sky_mid;
    uint32_t wave[6];                  /* back to front */
} NovaWallpaperTheme;

static const NovaWallpaperTheme nova_wallpaper_themes[] = {
    { "Sunset",
      NOVA_WALLPAPER_RGB(0x39, 0x0C, 0x3C), NOVA_WALLPAPER_RGB(0x6E, 0x1E, 0x55),
      { NOVA_WALLPAPER_RGB(0x86, 0x21, 0x44), NOVA_WALLPAPER_RGB(0xA8, 0x2E, 0x3A), NOVA_WALLPAPER_RGB(0xCB, 0x46, 0x2C),
        NOVA_WALLPAPER_RGB(0xE6, 0x6C, 0x22), NOVA_WALLPAPER_RGB(0xF2, 0x9C, 0x2F), NOVA_WALLPAPER_RGB(0xF7, 0xC8, 0x44) } },
    { "Ocean",
      NOVA_WALLPAPER_RGB(0x06, 0x1E, 0x3C), NOVA_WALLPAPER_RGB(0x12, 0x4A, 0x7A),
      { NOVA_WALLPAPER_RGB(0x16, 0x5A, 0x8C), NOVA_WALLPAPER_RGB(0x1A, 0x72, 0xA0), NOVA_WALLPAPER_RGB(0x20, 0x8C, 0xB0),
        NOVA_WALLPAPER_RGB(0x2C, 0xA6, 0xBE), NOVA_WALLPAPER_RGB(0x5A, 0xC4, 0xCC), NOVA_WALLPAPER_RGB(0x9C, 0xE0, 0xDA) } },
    { "Twilight",
      NOVA_WALLPAPER_RGB(0x0C, 0x0A, 0x1E), NOVA_WALLPAPER_RGB(0x24, 0x1C, 0x46),
      { NOVA_WALLPAPER_RGB(0x34, 0x26, 0x62), NOVA_WALLPAPER_RGB(0x46, 0x30, 0x7E), NOVA_WALLPAPER_RGB(0x5A, 0x3C, 0x98),
        NOVA_WALLPAPER_RGB(0x72, 0x4A, 0xB0), NOVA_WALLPAPER_RGB(0x90, 0x5E, 0xC4), NOVA_WALLPAPER_RGB(0xB4, 0x7C, 0xD6) } },
    { "Aurora",
      NOVA_WALLPAPER_RGB(29, 48, 79), NOVA_WALLPAPER_RGB(242, 180, 140),
      { NOVA_WALLPAPER_RGB(99, 111, 145), NOVA_WALLPAPER_RGB(46, 66, 96), NOVA_WALLPAPER_RGB(19, 37, 59),
        NOVA_WALLPAPER_RGB(110, 127, 159), NOVA_WALLPAPER_RGB(21, 40, 58), NOVA_WALLPAPER_RGB(8, 19, 31) } },
};
_Static_assert(sizeof(nova_wallpaper_themes) / sizeof(nova_wallpaper_themes[0]) == NOVA_WM_WALLPAPER_THEME_COUNT, "Wallpaper theme list");

/* Sine with millidegree input for smooth curves.  Returns sin * 2^16.
 * Bhaskara I approximation evaluated in 64-bit fixed point. */
static inline int nova_wallpaper_sine_q16(int64_t mdeg)
{
    mdeg %= 360000;
    if (mdeg < 0) mdeg += 360000;
    int sign = 1;
    if (mdeg > 180000) { mdeg -= 180000; sign = -1; }
    int64_t t   = mdeg * (180000 - mdeg);            /* 0 .. 8.1e9 */
    int64_t den = (int64_t)40500 * 1000000 - t;
    return sign * (int)((4 * t * 65536) / den);
}

typedef struct { int width, height, y; } NovaWallpaperWaveBounds;

static inline int NovaWallpaperWaveTop(NovaWallpaperWaveBounds bounds, unsigned layer, int x_256)
{
    static const int base[] = {58, 66, 73, 80, 87, 93};
    static const int amplitude[] = {6, 6, 5, 5, 4, 4};
    static const int phase[] = {0, 110, 220, 60, 190, 320};
    int period = bounds.width * 7 / 5;
    if (period < 1) period = 1;
    int64_t mdeg = (int64_t)phase[layer] * 1000 +
                   (int64_t)x_256 * 360000 / ((int64_t)period * 256);
    int y = bounds.y + bounds.height * base[layer] / 100;
    int amp = bounds.height * amplitude[layer] / 100;
    return y * 256 + (int)(((int64_t)amp * 256 * nova_wallpaper_sine_q16(mdeg)) >> 16);
}

typedef struct { int x, y, w, h; } NovaWallpaperRect;

typedef struct {
    void *context;
    void (*gradient)(void *context, NovaWallpaperRect rect, uint32_t top, uint32_t bottom);
    void (*fill)(void *context, NovaWallpaperRect rect, uint32_t color, unsigned opacity);
    void (*circle)(void *context, int cx, int cy, int radius, uint32_t color);
} NovaWallpaperDrawing;

/* Aurora's procedural sunrise, used when the bitmap is unavailable. */
static inline void NovaWallpaperDrawAurora(NovaWallpaperRect r, const NovaWallpaperDrawing *draw)
{
    const NovaWallpaperTheme *theme = &nova_wallpaper_themes[NOVA_WM_WALLPAPER_AURORA];
    int horizon = r.y + r.h * 68 / 100;
    draw->gradient(draw->context, (NovaWallpaperRect){r.x, r.y, r.w, horizon - r.y},
                   theme->sky_top, theme->sky_mid);
    draw->gradient(draw->context, (NovaWallpaperRect){r.x, horizon, r.w, r.y + r.h - horizon},
                   theme->wave[3], NOVA_WALLPAPER_RGB(13, 30, 49));
    if (r.w < 8 || r.h < 8) return;
    /* Planet, sunrise and its reflection in the water. */
    int sunx = r.x + r.w * 71 / 100;
    int suny = r.y + r.h * 53 / 100;
    int radius = r.h / 35;
    if (radius < 1) radius = 1;
    int planet = r.h / 4 < r.w / 4 ? r.h / 4 : r.w / 4;
    draw->circle(draw->context, r.x + r.w * 55 / 100, r.y + planet,
                 planet, NOVA_WALLPAPER_RGB(146, 157, 185));
    draw->circle(draw->context, r.x + r.w * 55 / 100 - planet / 10,
                 r.y + planet, planet * 9 / 10, NOVA_WALLPAPER_RGB(75, 96, 133));
    draw->circle(draw->context, sunx, suny, radius, NOVA_WALLPAPER_RGB(255, 239, 186));
    for (int i = 0; i < 20; i++) {
        int width = radius + i * r.w / 240;
        int ry = horizon + i * (r.h / 90 + 1);
        int rh = 1 + r.h / 350;
        if (ry + rh > r.y + r.h) break;
        draw->fill(draw->context, (NovaWallpaperRect){sunx - width, ry, width * 2, rh},
                   NOVA_WALLPAPER_RGB(255, 206, 155), 125 - i * 5);
    }
    /* A fixed seed keeps the skyline and stars stable across redraws. */
    uint32_t seed = 2030;
    for (int i = 0; i < 80; i++) {
        seed = seed * 1664525u + 1013904223u;
        int x = r.x + (int)(seed % (uint32_t)r.w);
        seed = seed * 1664525u + 1013904223u;
        int y = r.y + (int)(seed % (uint32_t)(r.h / 3 + 1));
        draw->fill(draw->context, (NovaWallpaperRect){x, y, 1, 1}, 0xFFFFFFu, 100);
    }
    for (int layer = 0; layer < 3; layer++) {
        int base = horizon + layer * r.h / 13;
        int step = r.w / 40 + 1;
        uint32_t city = theme->wave[layer];
        for (int x = r.x; x < r.x + r.w; x += step) {
            seed = seed * 1664525u + 1013904223u;
            int height = r.h / 16 + (int)(seed % (uint32_t)(r.h / 4 + 1));
            int width = step * 3 / 4;
            if (width < 1) width = 1;
            if (x + width > r.x + r.w) width = r.x + r.w - x;
            draw->fill(draw->context, (NovaWallpaperRect){x, base - height, width, height}, city, 255);
            if ((seed & 3) == 0)
                draw->fill(draw->context, (NovaWallpaperRect){x + width / 2, base - height - r.h / 25,
                           1, r.h / 25}, city, 255);
            if (layer > 0 && width > 5) {
                for (int y = base - height + 5; y < base - 3; y += 9)
                    draw->fill(draw->context, (NovaWallpaperRect){x + 3, y, width - 5, 1},
                               NOVA_WALLPAPER_RGB(255, 208, 148), 110);
            }
        }
    }
    /* Foreground riverbank; the city remains visible above the dock. */
    draw->gradient(draw->context, (NovaWallpaperRect){r.x, r.y + r.h * 92 / 100, r.w,
                   r.h - r.h * 92 / 100}, theme->wave[4], theme->wave[5]);
}
