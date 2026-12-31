/*
 * novalayer.h — windows of the desktop's own programs that are not among
 * the others: under them (the wallpaper and the icons), over them (the
 * dock, Start, menus), or over everything (the sign-in screen and UAC's
 * prompt); and what is drawn behind one's pixels
 *
 * novaui.dll's WmOpenLayer opens one; the kernel lets only the program it
 * is for have it (kernel/um/um_gui.c, CTL_LAYER).  Plain C: the kernel
 * includes this too.
 */
#pragma once

enum {
    LAYER_DESKTOP = -1,         /* novashell.exe's: a whole monitor, under every window */
    LAYER_NORMAL,
    LAYER_SHELL,                /* novashell.exe's: over every window */
    LAYER_SECURE,               /* logonui.exe's: while it is wanted (kernel/wm/logon.h) nothing else has the keyboard and the mouse */
};

typedef struct { int x, y, w, h; } NovaLayerRect;

typedef struct {
    int layer;                  /* LAYER_* */
    int quiet;                  /* it never takes the keyboard */
    int yields;                 /* it does not show while a full-screen program has the keyboard */
    int radius;                 /* the corners' */
    int blur;                   /* what is behind shows blurred this much (0: as it is) ... */
    int tint, tint_alpha;       /* ... under this colour (0x00BBGGRR) at this opacity */
    int nrect;                  /* only in these parts of the window (logical, from its top left), which alone */
    NovaLayerRect rect[2];      /* ... take the mouse; 0: all of it */
} NovaLayer;
