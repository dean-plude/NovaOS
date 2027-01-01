/*
 * novadwm.h — drawing the desktop: what dwm.exe asks of the kernel, which
 * has the windows and the screens (kernel/wm/wm.c, kernel/gdi/gdi.c)
 *
 *   NtNovaGuiCtl(arg, DWM_CTL, DWM_*, ptr)
 *
 * Only the dwm.exe that the desktop started may.  It waits for a scene,
 * draws it (or what changed of it) in memory of its own, the whole desktop
 * in the screens' pixels, and gives the kernel the part it drew, which
 * goes on the screens with the pointer over it.  Plain C: the kernel
 * includes this too.
 */
#pragma once

#include "novalayer.h"

#define DWM_CTL 73
enum {
    DWM_WAIT,                   /* ptr -> NovaDwmScene: waits until there is something to draw, and says all of it; 1 */
    DWM_PIXELS,                 /* arg a window's id; ptr = NovaDwmPixels: a part of what its program drew; its pixels per logical one, or 0 */
    DWM_ICON,                   /* arg a window's id; ptr -> its icon, DWM_ICON_PX squared pixels, 0xAARRGGBB; 1, or 0 if it has none */
    DWM_TITLE,                  /* arg a window's id; ptr -> NovaDwmTitle: its title, as novashell.exe drew it; 1, or 0 if it has none yet */
    DWM_SHOW,                   /* ptr = NovaDwmShow: shows a part of what was drawn; 1, or 0 if the screens are not as the scene said */
    DWM_POINTER,                /* arg a system pointer's number | scale << 16; ptr = its picture for monitors at that scale, as
                                 * user32 gives SetCursor's (um_gui.c's SET_CURSOR): { w, h, hot x, hot y, frames, steps }, each
                                 * step's { frame, 1/60 s }, and the frames' pixels; 1 */
};

#define DWM_WINDOWS  64
#define DWM_MONITORS 4
#define DWM_ICON_PX  32
#define DWM_TITLE_PX (840 * 16 * 4)         /* room for a title at two pixels per logical one */

/* NovaDwmWindow.flags */
#define DWM_W_ACTIVE    1                   /* it has the keyboard */
#define DWM_W_MAXIMIZED 2
#define DWM_W_POPUP     4                   /* square corners */
#define DWM_W_GLASS     8                   /* its pixels have an opacity of their own */
#define DWM_W_BACKDROP  16                  /* ... and what is behind them shows blurred */
#define DWM_W_TITLEBAR  32
#define DWM_W_BORDER    64
#define DWM_W_SHADOW    128
#define DWM_W_ICON      256                 /* DWM_ICON has one */
#define DWM_W_TITLE     512                 /* it has a title (DWM_TITLE) */

/* The title bar's buttons: a set in NovaDwmWindow.buttons, one in .hot */
#define DWM_B_MIN       1
#define DWM_B_MAX       2
#define DWM_B_CLOSE     4

enum { DWM_SECURE_OFF, DWM_SECURE_DIM, DWM_SECURE_HIDE };

/* All places are in logical pixels, from the primary monitor's top left */
typedef struct {
    int      id;
    unsigned flags;                         /* DWM_W_* */
    NovaLayerRect frame, client;
    NovaLayer look;                         /* (layer 0: a window with a frame) */
    unsigned ground, accent;                /* 0x00BBGGRR: behind its pixels (0xFF000000: nothing), and its mark without an icon */
    int      buttons, hot;                  /* DWM_B_*; the one the pointer is over */
} NovaDwmWindow;

typedef struct {
    unsigned layout;                        /* changes when the screens do */
    int      scale;                         /* device pixels per logical one */
    int      bgr;                           /* the screens' pixels are 0x00RRGGBB (0: 0x00BBGGRR) */
    int      monitors;
    NovaLayerRect monitor[DWM_MONITORS];    /* the primary first */
    NovaLayerRect desktop;                  /* all of them: what DWM_SHOW's pixels cover */
    int      all;                           /* everything may have changed, or only ... */
    NovaLayerRect part;                     /* ... this */
    unsigned back;                          /* changes when the windows under the others do */
    int      secure;                        /* DWM_SECURE_*: the sign-in screen or UAC's prompt is wanted */
    NovaLayerRect snap;                     /* where the window being dragged would be tiled (no width: nowhere) */
    int      windows;
    NovaDwmWindow window[DWM_WINDOWS];      /* those that show, the lowest first */
} NovaDwmScene;

typedef struct {
    NovaLayerRect part;                     /* of the client area, logical; smaller afterwards where the program has no pixels yet */
    unsigned long long out;                 /* -> them: 0xAABBGGRR */
    int      stride, rows;                  /* pixels in a row of @out, and how many rows it has room for */
} NovaDwmPixels;

typedef struct {
    int      w, h, scale;                   /* @w x @h pixels, @scale per logical one, */
    unsigned char px[DWM_TITLE_PX];         /* ... coverage only */
} NovaDwmTitle;

typedef struct {
    unsigned layout;                        /* the scene's */
    int      all;                           /* the whole desktop, or only ... */
    NovaLayerRect part;                     /* ... this */
    int      twice;                         /* (how it was drawn: a part did not do, so all of it was) */
    unsigned long long px;                  /* -> the desktop's pixels from its top left corner, rows without a gap */
} NovaDwmShow;
