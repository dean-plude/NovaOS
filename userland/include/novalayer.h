/*
 * novalayer.h — windows of the desktop's own programs that are not among
 * the others: over everything (the sign-in screen and UAC's prompt), and
 * what the desktop draws behind one
 *
 * novaui.dll's WmOpenLayer opens one; the kernel lets only the program it
 * is for have it (kernel/um/um_gui.c, CTL_LAYER).  Plain C: the kernel
 * includes this too.
 */
#pragma once

enum {
    LAYER_NORMAL,
    LAYER_SECURE,               /* logonui.exe's: while it is wanted (kernel/wm/logon.h) nothing else has the keyboard and the mouse */
};

typedef struct {
    int layer;                  /* LAYER_* */
    int radius;                 /* the corners' */
    int blur;                   /* what is behind shows blurred this much (0: as it is) ... */
    int tint, tint_alpha;       /* ... under this colour (0x00BBGGRR) at this opacity */
} NovaLayer;
