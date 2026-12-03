/* Private native raster target and damage fields for the WM wire protocol. */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define NOVA_WM_TARGET_MAX_BYTES (32u * 1024u * 1024u)

enum {
    NOVA_WM_TARGET_BGRX32 = 1,   /* bytes B, G, R, unused */
    NOVA_WM_TARGET_RGBX32 = 2,   /* bytes R, G, B, unused */
};

typedef struct NovaWmTargetMode {
    int32_t x, y;                /* device origin in the virtual desktop */
    uint32_t width, height;      /* virtual raster dimensions at the unified scale */
    uint32_t stride_bytes;
    uint32_t scale;              /* device pixels per logical pixel */
    uint32_t format;
    uint32_t screen_width, screen_height;  /* physical primary mode */
} NovaWmTargetMode;

typedef struct NovaWmTargetDamage {
    int32_t x, y;                /* absolute desktop logical coordinates */
    uint32_t width, height;
} NovaWmTargetDamage;

_Static_assert(sizeof(NovaWmTargetMode) == 36, "WM target mode ABI");
_Static_assert(offsetof(NovaWmTargetMode, format) == 24, "WM target format ABI");
_Static_assert(sizeof(NovaWmTargetDamage) == 16, "WM target damage ABI");
