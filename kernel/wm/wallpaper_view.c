/* Procedural themes and image cover shared by desktop and compositor. */
#include "wallpaper_view.h"
#include "shell_style.h"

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
_Static_assert(sizeof(g_themes) / sizeof(g_themes[0]) == NOVA_WM_WALLPAPER_THEME_COUNT, "Wallpaper theme list");

const char *WallpaperThemeName(unsigned theme)
{
    return theme < NOVA_WM_WALLPAPER_THEME_COUNT ? g_themes[theme].name : "";
}

/* @px (w x h) filling @r, its middle cut to @r's shape */
void WallpaperPaintCover(GdiRect r, const UINT32 *px, int w, int h)
{
    if (!px || w <= 0 || h <= 0 || r.w <= 0 || r.h <= 0) return;
    int dw = r.w, dh = r.h;
    if ((INT64)w * r.h > (INT64)h * r.w) dw = (int)((INT64)w * r.h / h);
    else                                 dh = (int)((INT64)h * r.w / w);
    GdiRect old = GdiClipRect();
    int x0 = r.x > old.x ? r.x : old.x, y0 = r.y > old.y ? r.y : old.y;
    int x1 = r.x + r.w < old.x + old.w ? r.x + r.w : old.x + old.w;
    int y1 = r.y + r.h < old.y + old.h ? r.y + r.h : old.y + old.h;
    if (x1 <= x0 || y1 <= y0) return;
    GdiSetClip(RECT(x0, y0, x1 - x0, y1 - y0));
    GdiDrawImage(RECT(r.x - (dw - r.w) / 2, r.y - (dh - r.h) / 2, dw, dh), px, w, h);
    GdiSetClip(old);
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

/* -----------------------------------------------------------------------
 * Wallpaper
 * ----------------------------------------------------------------------- */
#include "aurora.h"

typedef struct { int base, amp, phase, period; } Wave;   /* logical px, degrees */

/* y of the wave's top edge at x; both in 1/256 logical px */
static int wave_curve(int x_256, void *ctx)
{
    const Wave *w = ctx;
    INT64 mdeg = (INT64)w->phase * 1000 +
                 ((INT64)x_256 * 360000) / ((INT64)w->period * 256);
    return w->base * 256 + (int)(((INT64)w->amp * 256 * isin_q16(mdeg)) >> 16);
}

void WallpaperPaintTheme(unsigned theme, GdiRect r, const UINT32 *pixels, int width, int height)
{
    if (theme >= NOVA_WM_WALLPAPER_THEME_COUNT || r.w <= 0 || r.h <= 0) return;
    if (theme == NOVA_WM_WALLPAPER_AURORA) {
        if (pixels) WallpaperPaintCover(r, pixels, width, height);
        else aurora_wallpaper(r);
        GdiAlphaFill(r, GDI_C(7, 11, 24), 48);
        return;
    }
    const Theme *t = &g_themes[theme];
    GdiGradientV(r, t->sky_top, t->sky_mid);
    static const int base[6]  = { 58, 66, 73, 80, 87, 93 };
    static const int amp[6]   = { 6, 6, 5, 5, 4, 4 };
    static const int phase[6] = { 0, 110, 220, 60, 190, 320 };
    for (int i = 0; i < 6; i++) {
        Wave w = { r.y + (r.h * base[i]) / 100, (r.h * amp[i]) / 100, phase[i],
                   (r.w * 7) / 5 > 0 ? (r.w * 7) / 5 : 1 };
        GdiFillUnderCurve(r, wave_curve, &w, t->wave[i]);
    }
}

void WallpaperPaintPreviewDock(GdiRect r)
{
    int dw = r.w / 2, dh = r.h / 10 > 4 ? r.h / 10 : 4;
    GdiRoundAlpha(RECT(r.x + (r.w - dw) / 2, r.y + r.h - dh - 4, dw, dh), dh / 2, GLASS_TINT, 200);
}

bool WallpaperPaintSnapshot(const NovaWmWallpaperPaint *paint, GdiRect r, const UINT32 *pixels, size_t bytes)
{
    if (!paint || paint->reserved || paint->theme >= NOVA_WM_WALLPAPER_THEME_COUNT ||
        r.x < -32768 || r.x > 32768 || r.y < -32768 || r.y > 32768 ||
        r.w <= 0 || r.w > 32768 || r.h <= 0 || r.h > 32768)
        return false;

    const NovaWmWallpaperImage *image = &paint->image;
    if (image->reserved) return false;
    if (image->adoption) {
        if (paint->theme != NOVA_WM_WALLPAPER_AURORA || !pixels || !image->width || !image->height ||
            image->width > NOVA_WM_WALLPAPER_MAX_DIM || image->height > NOVA_WM_WALLPAPER_MAX_DIM ||
            bytes > NOVA_WM_WALLPAPER_MAX_BYTES || bytes != image->bytes ||
            bytes != (size_t)image->width * image->height * sizeof(UINT32))
            return false;
    } else if (image->width || image->height || image->bytes || pixels || bytes) {
        return false;
    }
    WallpaperPaintTheme(paint->theme, r, pixels, (int)image->width, (int)image->height);
    return true;
}
