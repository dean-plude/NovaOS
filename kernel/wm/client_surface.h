/* Paint a clipped Win32 client bitmap through a caller-provided reader. */
#pragma once

#include "../gdi/gdi.h"

typedef struct {
    GdiRect destination;         /* visible client area in desktop logical pixels */
    int client_w, client_h;      /* whole client area in logical pixels */
    int src_x, src_y;            /* logical pixels clipped off by an embedding parent */
    int bitmap_w, bitmap_h;      /* backing dimensions in bitmap pixels */
    int stride;                  /* bitmap pixels per row */
    int scale;                   /* bitmap pixels per logical pixel (1 or 2) */
} WmClientSurface;

/* Logical destination backed by complete source pixels, before the GDI clip. */
GdiRect WmClientSurfaceExtent(const WmClientSurface *surface);

/* Offsets and counts are in bitmap pixels, packed as COLORREF. */
typedef bool (*WmReadClientPixels)(void *context, UINT64 offset, UINT32 *dst, size_t count);

/* Draw according to the active GDI clip. The caller supplies a valid surface
 * descriptor and scratch storage for scale bitmap rows. Return the number of
 * source bytes drawn. Stop at the first failed read without blitting an
 * incomplete logical row. */
UINT64 WmPaintClientSurface(const WmClientSurface *surface, UINT32 *rows, size_t capacity,
                            WmReadClientPixels read_pixels, void *context);
