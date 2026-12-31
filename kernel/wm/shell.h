/*
 * shell.h — the kernel's half of the desktop's programs: novashell.exe
 *
 * Start, the dock, the tray, menus, Alt+Tab's picture, the wallpaper and
 * the desktop's icons are novashell.exe's (userland/programs/novashell.c),
 * one for each sign-in, which the desktop loop starts, and starts again if
 * it ends.  Here is what it hears and may do (novashell.h): the keys the
 * desktop takes for itself, the list of windows, programs' tray icons, and
 * what programs ask to have opened.  Everything under DesktopLock.
 */
#pragma once

#include "../include/types.h"
#include "../gdi/gdi.h"

/* Every pass of the desktop loop: starts what should run, and tells it
 * what changed.  @signed_in: someone is, so there is a desktop to show */
void ShellPoll(bool signed_in);

/* The user asked for it: SHELL_ASK_* (novashell.h).  For Start, what is
 * typed next waits until it is there (ShellWaiting) */
void ShellAsk(UINT32 what);
/* The menu of window @id's title bar */
void ShellMenu(int id, int x, int y);
/* A key typed now is for a window of the shell's that is still on its way */
bool ShellWaiting(void);

/* Open @path (a file, a folder, "ms-settings:display", "nova-app:calendar")
 * as a double click does; false: there is none, or too many wait */
bool ShellOpen(const char *path);

/* Alt+Tab shows @n windows with @sel chosen; 0: it does not */
void ShellSwitcher(const int *ids, int n, int sel);

/* Where the dock has programs' tray icon @slot (UmTrayList); false: nowhere */
bool ShellTrayRect(int slot, GdiRect *r);

/* NtNovaGuiCtl(@arg, SHELL_CTL, @op, @ptr) */
UINT64 ShellCtl(UINT64 arg, UINT64 op, UINT64 ptr);
