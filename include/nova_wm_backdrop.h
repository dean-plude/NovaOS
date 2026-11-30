/* Ordinary desktop wallpaper and the logical rectangles it fills. */
#pragma once

#include "nova_wm_scene_frames.h"
#include "nova_wm_wallpaper.h"

#define NOVA_WM_BACKDROP_MAX_HEADS 4

typedef struct NovaWmBackdropPaint {
    NovaWmWallpaperPaint wallpaper;
    uint32_t count, scale;
    NovaWmSceneRect heads[NOVA_WM_BACKDROP_MAX_HEADS];
} NovaWmBackdropPaint;

_Static_assert(sizeof(NovaWmBackdropPaint) == 104, "WM backdrop paint ABI");
