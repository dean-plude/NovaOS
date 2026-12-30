/*
 * ui.h — the look and the controls the built-in apps share (Windows 11 dark)
 *
 * Compiled twice until the last built-in app has left the kernel: here for
 * the apps still on the desktop thread, and into novaui.dll for those that
 * are programs (docs/design/small-kernel.md).
 */

#pragma once

#include "../include/types.h"
#include "../gdi/gdi.h"
#include "../wm/input.h"

#define UI_BG        GDI_C(0x27, 0x27, 0x27)   /* window client */
#define UI_PANEL     GDI_C(0x20, 0x20, 0x20)   /* sidebars / toolbars */
#define UI_CARD      GDI_C(0x2F, 0x2F, 0x2F)
#define UI_HOVER     GDI_C(0x3A, 0x3A, 0x3A)
#define UI_SELECT    GDI_C(0x3D, 0x4A, 0x57)
#define UI_LINE      GDI_C(0x3A, 0x3A, 0x3A)
#define UI_TEXT      GDI_C(0xFF, 0xFF, 0xFF)
#define UI_TEXT2     GDI_C(0xC5, 0xC5, 0xC5)
#define UI_TEXT3     GDI_C(0x8A, 0x8A, 0x8A)
#define UI_ACCENT    GDI_C(0x4C, 0xC2, 0xFF)
#define UI_ACCENT_BG GDI_C(0x00, 0x5A, 0x9E)

bool UiHit(GdiRect r, int x, int y);
void UiButton(GdiRect r, const char *label, bool primary);

/* A scroll bar for the built-in apps, with user32's parts and behaviour
 * (userland/user32/scroll.c): two arrows, the trough and a thumb sized to
 * the page.  The range and page are in the app's units (rows, pixels), as
 * SetScrollInfo's are; pos is the first unit in view.  The app sets the
 * range and draws it in on_paint, passes presses, moves and releases to
 * UiScrollMouse and calls UiScrollTick from on_tick (held arrows and the
 * held trough repeat). */
#define UI_SB_W 17                        /* thickness (user32's SM_CXVSCROLL) */
typedef struct {
    int     max, page, pos;               /* units 0..max-1; page of them shown */
    int     line;                         /* units an arrow click moves */
    bool    vert;
    GdiRect r;                            /* client-relative, as last drawn (w 0: not shown) */
    int     held;                         /* the part held down (UI_SB_*), or UI_SB_NONE (0) */
    int     grab;                         /* thumb drag: the pointer's offset in the thumb */
    int     px, py;                       /* the pointer while held */
    UINT64  next;                         /* the next repeat (UiTicks) */
} UiScroll;
enum { UI_SB_NONE, UI_SB_UP, UI_SB_PAGEUP, UI_SB_THUMB, UI_SB_PAGEDOWN, UI_SB_DOWN };

/* The range: @max units, @page of them in view; pos is kept inside it */
void UiScrollSet(UiScroll *s, int max, int page);
bool UiScrollNeeded(const UiScroll *s);    /* more units than fit in a page */
void UiScrollTo(UiScroll *s, int pos);     /* clamped to 0..max-page */
/* Draw it at @r (client-relative) in client @c; an unneeded bar is not
 * drawn and takes no input */
void UiScrollDraw(UiScroll *s, GdiRect r, GdiRect c);
/* A mouse event at client (x, y): true if the bar took it (a press on it,
 * or a move or release while it is held) */
bool UiScrollMouse(UiScroll *s, WmMouseMsg msg, int x, int y);
bool UiScrollTick(UiScroll *s);            /* a held arrow or trough repeats: true if pos moved */

/* Time in hundredths of a second: the scheduler's ticks in the kernel,
 * the system's uptime in novaui.dll */
UINT64 UiTicks(void);
