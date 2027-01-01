/*
 * dwm.h — the kernel's half of drawing the desktop: dwm.exe (novadwm.h)
 */
#pragma once

#include "../include/types.h"
#include "../gdi/gdi.h"

struct WND;

/* Every pass of the desktop loop, with the desktop lock: dwm.exe draws
 * what changed */
void DwmPoll(void);

/* NtNovaGuiCtl(@arg, DWM_CTL, @op, @ptr) */
UINT64 DwmCtl(UINT64 arg, UINT64 op, UINT64 ptr);

/* um_gui.c: the system pointer @id for monitors at @scale, drawn by the
 * caller: a shape as CTL_SET_CURSOR takes one, at user address @ptr */
bool UmPointerFromUser(int id, int scale, UINT64 ptr);

/* um_gui.c: copies what the program of window @w drew of @part of its
 * client area (logical) to user address @out of the caller's, which has
 * @stride pixels a row and @rows of them; *@part becomes what there was of
 * it.  How many pixels it drew per logical one each way, or 0.  Desktop
 * lock. */
int UmWindowPixels(struct WND *w, GdiRect *part, UINT64 out, int stride, int rows);
