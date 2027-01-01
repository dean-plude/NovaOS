/*
 * gdi.h — the screens: monitors, showing what dwm.exe drew, and the
 * pointer.  Programs draw: novaui.dll's shapes and text (paint.h), dwm.exe
 * the desktop with them
 *
 * Coordinates are LOGICAL pixels.  On high-resolution displays there is an
 * integer scale factor (GdiScale()) and everything is drawn at full DEVICE
 * resolution, so a 2x display shows the same layout with twice the detail
 * rather than bigger pixels.
 */

#pragma once

#include "../include/types.h"
#include "../hal/framebuffer.h"

/* -----------------------------------------------------------------------
 * Colors — 0x00BBGGRR (same layout as FB_COLOR)
 * ----------------------------------------------------------------------- */
typedef UINT32 GdiColor;

#define GDI_C(r,g,b)    FB_COLOR((r),(g),(b))
#define GDI_R(c)        ((UINT32)(c) & 0xFFu)
#define GDI_G(c)        (((UINT32)(c) >>  8) & 0xFFu)
#define GDI_B(c)        (((UINT32)(c) >> 16) & 0xFFu)

#define GDI_BLACK       GDI_C(0x00,0x00,0x00)
#define GDI_WHITE       GDI_C(0xFF,0xFF,0xFF)
#define GDI_GRAY        GDI_C(0x80,0x80,0x80)
#define GDI_LGRAY       GDI_C(0xC8,0xC8,0xC8)
#define GDI_DGRAY       GDI_C(0x28,0x28,0x30)
#define GDI_TRANSPARENT ((GdiColor)0xFF000000u)

typedef struct { int x, y, w, h; } GdiRect;
#define RECT(x_,y_,w_,h_) ((GdiRect){(x_),(y_),(w_),(h_)})

/* A point in 1/16 logical pixels, for sub-pixel polygon vertices */
typedef struct { int x, y; } GdiPoint;
#define GDI_PT(x_,y_)   ((GdiPoint){ (int)((x_) * 16), (int)((y_) * 16) })

/* -----------------------------------------------------------------------
 * Lifecycle and surface
 * ----------------------------------------------------------------------- */
bool GdiInitialize(void);
/* The display mode changed: re-read the surface, resize the back buffer
 * (its contents are lost: redraw everything). */
bool GdiDisplayChanged(void);

int  GdiScreenW(void);     /* logical size */
int  GdiScreenH(void);
int  GdiScale(void);       /* device pixels per logical pixel (1..GDI_MAX_SCALE) */
#define GDI_MAX_SCALE 2

/* -----------------------------------------------------------------------
 * Monitors: one per display head (hal/display.h).  They share one logical
 * coordinate space, the virtual desktop: monitor 0, the primary, is at
 * (0, 0) and GdiScreenW/H are its size; the others sit next to it (left
 * or above it means negative coordinates).  Each has its own scale; the
 * desktop is drawn at GdiScale(), the largest, and a monitor at half of
 * it shows each 2x2 block averaged.
 * ----------------------------------------------------------------------- */
#define GDI_MAX_MONITORS 4
int     GdiMonitorCount(void);
GdiRect GdiMonitorRect(int i);            /* logical */
int     GdiMonitorScale(int i);           /* 1 (96 DPI) or 2 (192 DPI) */
GdiRect GdiVirtualRect(void);             /* the union of the monitors */
int     GdiMonitorAt(int x, int y);       /* the monitor holding a point, or -1 */
/* The monitor a rectangle overlaps most, or the one nearest to it */
int     GdiMonitorNearest(GdiRect r);
/* Move a point that is on no monitor to the nearest point that is */
void    GdiClampToMonitors(int *x, int *y);
/* Place monitor @i (>= 1) with its top left at (x, y); it must touch a
 * monitor before it without overlapping any, else it goes to the right
 * of them.  Takes effect at the next GdiDisplayChanged(). */
void    GdiSetMonitorOrigin(int i, int x, int y);
/* Monitor @i (>= 1) was unplugged: the places set for the later ones move
 * up with them (call GdiDisplayChanged() after) */
void    GdiForgetMonitor(int i);
/* The DPI DPI-aware programs see on monitor @i: 96 (the default; programs
 * draw in logical pixels and the GDI scales them up) or 192 (they draw in
 * the screen's own pixels).  192 takes effect only on a monitor at scale 2;
 * GdiMonitorDpi says what is in effect.  Kept by head, like the origins. */
void    GdiSetMonitorDpi(int i, int dpi);
int     GdiMonitorDpi(int i);

/* -----------------------------------------------------------------------
 * Frames: dwm.exe draws them (novadwm.h)
 * ----------------------------------------------------------------------- */
/* A number for the screens as they are now, another one after each change
 * (0: no screen), and the order of their pixels' colours */
UINT32 GdiLayout(bool *bgr);
/* The user memory @px has the virtual desktop in device pixels, rows from
 * its top left corner without a gap: takes @r of it (logical; NULL: all)
 * and copies it to the screens.  With page flipping it lands on the page
 * off screen: anything drawn straight to the screen after it (the pointer)
 * goes there too, and GdiFlip() shows the page.  False: not memory of the
 * caller's.  Desktop lock. */
bool GdiShow(const GdiRect *r, UINT64 px);
void GdiFlip(void);
void GdiReadScreen(int x, int y, int w, int h, UINT32 *out);   /* logical px as 0x00RRGGBB */

/* -----------------------------------------------------------------------
 * Screen overlay (drawn straight to the screen, not the back buffer)
 *
 * Used for the mouse pointer.  Draw saves the pixels it covers and Erase
 * puts them back; after GdiShow() the saved pixels are stale, so just
 * draw again without erasing.  Positions are DEVICE pixels (the arrow's
 * tip), so the pointer is rendered at native resolution.
 * ----------------------------------------------------------------------- */
void GdiCursorErase(int dev_x, int dev_y);
/* The screen the pointer was drawn on went away (a monitor unplugged):
 * forget what was under it instead of putting it back */
void GdiCursorForget(void);
/* Where the pointer is drawn: on which head's screen, and where in its
 * pixels; false when it is not drawn */
bool GdiCursorBox(int *head, GdiRect *r);
/* System pointer @id (OCR_*, syscursor.h) with its hot spot at the device
 * pixel; @phase turns the busy ring */
void GdiCursorDrawSys(int dev_x, int dev_y, int id, int phase);

/* A program's pointer (SetCursor): w x h logical pixels with its hot spot,
 * one or more frames (animated cursors, .ani) shown in the order of
 * steps[], each for its own number of scheduler ticks.  Pixels are
 * 0xAARRGGBB, not premultiplied, frame after frame.  hidden: no pointer
 * (SetCursor(NULL), ShowCursor below zero).  dev: the pixels and hot spot
 * are device pixels (an image made for the display's scale), drawn 1:1.
 * sys: no pixels; the system pointer with that OCR_* number. */
#define GDI_CURSOR_MAX     64       /* logical pixels, either side */
#define GDI_CURSOR_FRAMES  64
#define GDI_CURSOR_STEPS   256
typedef struct GdiCursorShape {
    int     w, h, hot_x, hot_y;
    bool    hidden, dev;
    int     sys;
    int     nframes, nsteps;
    UINT32  total;                  /* ticks for one pass of the steps */
    struct { UINT16 frame; UINT32 ticks; } steps[GDI_CURSOR_STEPS];
    UINT32  argb[];                 /* nframes * w * h */
} GdiCursorShape;

/* Draws frame @frame of @shape with its hot spot at the device pixel */
void GdiCursorDrawShape(int dev_x, int dev_y, const GdiCursorShape *shape, int frame);
