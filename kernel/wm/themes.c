/*
 * themes.c — the desktop's colour themes and the scenes they draw (themes.h)
 */
#include "themes.h"

typedef struct {
    const char *name;
    GdiColor sky_top, sky_mid;
    GdiColor wave[6];                  /* back to front */
} Theme;

static const Theme g_themes[] = {
    { "Sunset",
      GDI_C(0x39, 0x0C, 0x3C), GDI_C(0x6E, 0x1E, 0x55),
      { GDI_C(0x86, 0x21, 0x44), GDI_C(0xA8, 0x2E, 0x3A), GDI_C(0xCB, 0x46, 0x2C),
        GDI_C(0xE6, 0x6C, 0x22), GDI_C(0xF2, 0x9C, 0x2F), GDI_C(0xF7, 0xC8, 0x44) } },
    { "Ocean",
      GDI_C(0x06, 0x1E, 0x3C), GDI_C(0x12, 0x4A, 0x7A),
      { GDI_C(0x16, 0x5A, 0x8C), GDI_C(0x1A, 0x72, 0xA0), GDI_C(0x20, 0x8C, 0xB0),
        GDI_C(0x2C, 0xA6, 0xBE), GDI_C(0x5A, 0xC4, 0xCC), GDI_C(0x9C, 0xE0, 0xDA) } },
    { "Twilight",
      GDI_C(0x0C, 0x0A, 0x1E), GDI_C(0x24, 0x1C, 0x46),
      { GDI_C(0x34, 0x26, 0x62), GDI_C(0x46, 0x30, 0x7E), GDI_C(0x5A, 0x3C, 0x98),
        GDI_C(0x72, 0x4A, 0xB0), GDI_C(0x90, 0x5E, 0xC4), GDI_C(0xB4, 0x7C, 0xD6) } },
    { "Aurora",
      GDI_C(29, 48, 79), GDI_C(242, 180, 140),
      { GDI_C(99, 111, 145), GDI_C(46, 66, 96), GDI_C(19, 37, 59),
        GDI_C(110, 127, 159), GDI_C(21, 40, 58), GDI_C(8, 19, 31) } },
};

int         ThemeCount(void)   { return (int)(sizeof(g_themes) / sizeof(g_themes[0])); }
const char *ThemeName(int i)   { return i >= 0 && i < ThemeCount() ? g_themes[i].name : ""; }

/* Aurora's procedural sunrise: no bitmap allocation or disk access during
 * painting. Coordinates are relative to r so previews and other monitors
 * use exactly the same scene as the primary display. */
static void aurora_wallpaper(GdiRect r)
{
    int horizon = r.y + r.h * 68 / 100;
    GdiGradientV(RECT(r.x, r.y, r.w, horizon - r.y),
                 GDI_C(29, 48, 79), GDI_C(242, 180, 140));
    GdiGradientV(RECT(r.x, horizon, r.w, r.y + r.h - horizon),
                 GDI_C(110, 127, 159), GDI_C(13, 30, 49));
    if (r.w < 8 || r.h < 8) return;
    /* Planet, sunrise and its reflection in the water. */
    int sunx = r.x + r.w * 71 / 100;
    int suny = r.y + r.h * 53 / 100;
    int radius = r.h / 35;
    if (radius < 1) radius = 1;
    int planet = r.h / 4 < r.w / 4 ? r.h / 4 : r.w / 4;
    GdiFillCircle(r.x + r.w * 55 / 100, r.y + planet,
                  planet, GDI_C(146, 157, 185));
    GdiFillCircle(r.x + r.w * 55 / 100 - planet / 10,
                  r.y + planet, planet * 9 / 10,
                  GDI_C(75, 96, 133));
    GdiFillCircle(sunx, suny, radius, GDI_C(255, 239, 186));
    for (int i = 0; i < 20; i++) {
        int width = radius + i * r.w / 240;
        int ry = horizon + i * (r.h / 90 + 1);
        int rh = 1 + r.h / 350;
        if (ry + rh > r.y + r.h) break;
        GdiAlphaFill(RECT(sunx - width, ry, width * 2, rh),
                     GDI_C(255, 206, 155), 125 - i * 5);
    }
    /* A fixed seed keeps the skyline and stars stable across redraws. */
    UINT32 seed = 2030;
    for (int i = 0; i < 80; i++) {
        seed = seed * 1664525u + 1013904223u;
        int x = r.x + (int)(seed % (UINT32)r.w);
        seed = seed * 1664525u + 1013904223u;
        int y = r.y + (int)(seed % (UINT32)(r.h / 3 + 1));
        GdiAlphaFill(RECT(x, y, 1, 1), GDI_WHITE, 100);
    }
    for (int layer = 0; layer < 3; layer++) {
        int base = horizon + layer * r.h / 13;
        int step = r.w / 40 + 1;
        GdiColor city = layer == 0 ? GDI_C(99, 111, 145) :
                        layer == 1 ? GDI_C(46, 66, 96) : GDI_C(19, 37, 59);
        for (int x = r.x; x < r.x + r.w; x += step) {
            seed = seed * 1664525u + 1013904223u;
            int height = r.h / 16 + (int)(seed % (UINT32)(r.h / 4 + 1));
            int width = step * 3 / 4;
            if (width < 1) width = 1;
            if (x + width > r.x + r.w) width = r.x + r.w - x;
            GdiFillRect(RECT(x, base - height, width, height), city);
            if ((seed & 3) == 0)
                GdiFillRect(RECT(x + width / 2, base - height - r.h / 25,
                                 1, r.h / 25), city);
            if (layer > 0 && width > 5) {
                for (int y = base - height + 5; y < base - 3; y += 9)
                    GdiAlphaFill(RECT(x + 3, y, width - 5, 1),
                                 GDI_C(255, 208, 148), 110);
            }
        }
    }
    /* Foreground riverbank; the city remains visible above the dock. */
    GdiGradientV(RECT(r.x, r.y + r.h * 92 / 100, r.w,
                      r.h - r.h * 92 / 100),
                 GDI_C(21, 40, 58), GDI_C(8, 19, 31));
}

/* Sine with millidegree input for smooth curves.  Returns sin * 2^16.
 * Bhaskara I approximation evaluated in 64-bit fixed point. */
static int isin_q16(INT64 mdeg)
{
    mdeg %= 360000;
    if (mdeg < 0) mdeg += 360000;
    int sign = 1;
    if (mdeg > 180000) { mdeg -= 180000; sign = -1; }
    INT64 t   = mdeg * (180000 - mdeg);            /* 0 .. 8.1e9 */
    INT64 den = (INT64)40500 * 1000000 - t;
    return sign * (int)((4 * t * 65536) / den);
}

typedef struct { int base, amp, phase, period; } Wave;   /* logical px, degrees */

/* y of the wave's top edge at x; both in 1/256 logical px */
static int wave_curve(int x_256, void *ctx)
{
    const Wave *w = ctx;
    INT64 mdeg = (INT64)w->phase * 1000 +
                 ((INT64)x_256 * 360000) / ((INT64)w->period * 256);
    return w->base * 256 + (int)(((INT64)w->amp * 256 * isin_q16(mdeg)) >> 16);
}

void ThemeDraw(int i, GdiRect r)
{
    if (r.w <= 0 || r.h <= 0 || i < 0 || i >= ThemeCount()) return;
    if (i == THEME_AURORA) { aurora_wallpaper(r); return; }
    const Theme *t = &g_themes[i];
    GdiGradientV(r, t->sky_top, t->sky_mid);
    static const int base[6]  = { 58, 66, 73, 80, 87, 93 };
    static const int amp[6]   = { 6, 6, 5, 5, 4, 4 };
    static const int phase[6] = { 0, 110, 220, 60, 190, 320 };
    for (int k = 0; k < 6; k++) {
        Wave w = { r.y + (r.h * base[k]) / 100, (r.h * amp[k]) / 100, phase[k],
                   (r.w * 7) / 5 > 0 ? (r.w * 7) / 5 : 1 };
        GdiFillUnderCurve(r, wave_curve, &w, t->wave[k]);
    }
}
