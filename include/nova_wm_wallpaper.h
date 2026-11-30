/* Private draw-only wallpaper state for the ordinary desktop compositor. */
#pragma once

#include <stddef.h>
#include <stdint.h>

enum {
    NOVA_WM_WALLPAPER_SUNSET = 0,
    NOVA_WM_WALLPAPER_OCEAN = 1,
    NOVA_WM_WALLPAPER_TWILIGHT = 2,
    NOVA_WM_WALLPAPER_AURORA = 3,
    NOVA_WM_WALLPAPER_THEME_COUNT = 4,
};

#define NOVA_WM_WALLPAPER_MAX_DIM 4096u
#define NOVA_WM_WALLPAPER_MAX_BYTES (16u * 1024u * 1024u)
#define NOVA_WM_WALLPAPER_SLICE_MAX (64u * 1024u)
#define NOVA_WM_WALLPAPER_THUMB_WIDTH 192
#define NOVA_WM_WALLPAPER_THUMB_HEIGHT 108
#define NOVA_WM_WALLPAPER_THUMB_PIXELS (NOVA_WM_WALLPAPER_THUMB_WIDTH * NOVA_WM_WALLPAPER_THUMB_HEIGHT)

/* Nonzero adoption ID identifies an immutable, tightly packed image of
 * straight-alpha 0xAARRGGBB pixels, independent of scene/cache generation.
 * An all-zero image means the theme has no adopted picture. */
typedef struct NovaWmWallpaperImage {
    uint64_t adoption;
    uint32_t width, height, bytes, reserved;
} NovaWmWallpaperImage;

typedef struct NovaWmWallpaperPaint {
    NovaWmWallpaperImage image;
    uint32_t theme, reserved;
} NovaWmWallpaperPaint;

_Static_assert(sizeof(NovaWmWallpaperImage) == 24, "WM wallpaper image ABI");
_Static_assert(offsetof(NovaWmWallpaperPaint, theme) == 24, "WM wallpaper theme layout");
_Static_assert(sizeof(NovaWmWallpaperPaint) == 32, "WM wallpaper paint ABI");
