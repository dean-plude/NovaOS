/* Procedural themes and image cover shared by desktop and compositor. */
#include "wallpaper_view.h"
#include "../../include/nova_shell_style.h"
#include "../../include/nova_wallpaper_theme.h"

const char *WallpaperThemeName(unsigned theme)
{
    return theme < NOVA_WM_WALLPAPER_THEME_COUNT ? nova_wallpaper_themes[theme].name : "";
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

typedef struct { NovaWallpaperWaveBounds bounds; unsigned layer; } Wave;

static int wave_curve(int x_256, void *ctx)
{
    const Wave *wave = ctx;
    return NovaWallpaperWaveTop(wave->bounds, wave->layer, x_256);
}

static void aurora_gradient(void *ctx, NovaWallpaperRect r, uint32_t top, uint32_t bottom)
{
    (void)ctx;
    GdiGradientV(RECT(r.x, r.y, r.w, r.h), top, bottom);
}

static void aurora_fill(void *ctx, NovaWallpaperRect r, uint32_t color, unsigned opacity)
{
    (void)ctx;
    if (opacity == 255) GdiFillRect(RECT(r.x, r.y, r.w, r.h), color);
    else GdiAlphaFill(RECT(r.x, r.y, r.w, r.h), color, opacity);
}

static void aurora_circle(void *ctx, int cx, int cy, int radius, uint32_t color)
{
    (void)ctx;
    GdiFillCircle(cx, cy, radius, color);
}

void WallpaperPaintTheme(unsigned theme, GdiRect r, const UINT32 *pixels, int width, int height)
{
    if (theme >= NOVA_WM_WALLPAPER_THEME_COUNT || r.w <= 0 || r.h <= 0) return;
    if (theme == NOVA_WM_WALLPAPER_AURORA) {
        if (pixels) WallpaperPaintCover(r, pixels, width, height);
        else {
            const NovaWallpaperDrawing drawing = {
                .gradient = aurora_gradient, .fill = aurora_fill, .circle = aurora_circle,
            };
            NovaWallpaperDrawAurora((NovaWallpaperRect){r.x, r.y, r.w, r.h}, &drawing);
        }
        GdiAlphaFill(r, NOVA_WALLPAPER_AURORA_SHADE, NOVA_WALLPAPER_AURORA_SHADE_OPACITY);
        return;
    }
    const NovaWallpaperTheme *t = &nova_wallpaper_themes[theme];
    GdiGradientV(r, t->sky_top, t->sky_mid);
    for (unsigned i = 0; i < 6; i++) {
        Wave w = {{r.w, r.h, r.y}, i};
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
