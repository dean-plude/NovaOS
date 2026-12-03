/* Private interface between the desktop rasterizer and its display adapter. */
#pragma once

#include "gdi.h"
#include "font.h"

typedef struct {
    UINT32 *base;                /* device pixel at (x0, y0), owned by the caller */
    int stride;                  /* pixels per row, tight except for direct scanout */
    int x0, y0, x1, y1;          /* virtual desktop bounds in device pixels, containing (0, 0) */
    int scale;                   /* device pixels per logical pixel */
    int screen_w, screen_h;      /* primary display size in device pixels */
    bool bgr;                    /* byte 0 of each pixel is blue */
    bool direct;                 /* no off-screen buffer */
} GdiRenderTarget;

/* Install a target and reset frame and clip bounds. NULL makes it unavailable.
 * Discard the frame cache before changing the backing allocation or geometry. */
void GdiRasterSetTarget(const GdiRenderTarget *target);
/* The last installed target, even after it becomes unavailable. */
const GdiRenderTarget *GdiRasterGetTarget(void);
bool GdiRasterReady(void);
GdiRect GdiRasterFrameBounds(void);    /* device pixels */
void GdiRasterDiscardCache(void);      /* before replacing the back buffer */

/* Capture vector artwork as straight-alpha ARGB without changing the current
 * target. Both buffers have (size * scale)^2 pixels. The callback draws at
 * (0, 0) in logical pixels and uses source-over blending. */
void GdiRasterCaptureIcon(UINT32 *argb, UINT32 *matte, int size, int scale,
                          void (*paint)(const void *context, int size), const void *context);

/* Under DesktopLock, read the saved full background as tight native pixels,
 * starting at target (x0, y0). Capture the generation with the target mode.
 * Every slice must match that generation. The destination is kernel scratch.
 * The broker authorizes access and checks the generation again at present. */

/* Resample straight-alpha pixels with the same rounding as GdiDrawImage.
 * Source and destination are distinct and have positive dimensions. */
void GdiResampleImage(UINT32 *dst, int stride, int dw, int dh, const UINT32 *src, int sw, int sh);

typedef struct { UINT32 *pixels; int stride, w, h, scale; } GdiCursorTarget;

#define GDI_CURSOR_BUFFER_SIDE (GDI_CURSOR_MAX * GDI_MAX_SCALE)
typedef struct {
    GdiRect rect;
    UINT32 pixels[GDI_CURSOR_BUFFER_SIDE * GDI_CURSOR_BUFFER_SIDE];
} GdiCursorSave;

void GdiRasterCursorBlit(const GdiCursorTarget *target, int x, int y,
                         const UINT32 *argb, int w, int h, int hx, int hy, int scale,
                         GdiCursorSave *saved);
void GdiRasterCursorRestore(UINT32 *pixels, int stride, const GdiCursorSave *saved);
