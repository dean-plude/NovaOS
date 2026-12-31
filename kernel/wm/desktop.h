/*
 * desktop.h — the desktop loop: input, display modes, power and drawing
 *
 * The windows are wm.h's.  What is around them (the wallpaper, the icons,
 * the dock, Start, menus) is novashell.exe's (shell.h), and what is over
 * them all (the sign-in screen, UAC's prompt) is logonui.exe's (logon.h);
 * the loop starts both, and again if one ends.
 */

#pragma once

#include "../include/types.h"
#include "../gdi/gdi.h"

/* Must be called after WmInitialize() and GdiInitialize(). */
void DesktopInitialize(void);

/* Window-manager event loop; runs as the 'desktop' kernel thread.
 * Polls PS/2 input, drives the cursor, and recomposites on change. */
void DesktopRun(void *arg);

/* Shut down, restart or sleep from any thread: the desktop loop saves
 * drive C: and does it (NtShutdownSystem, ExitWindowsEx, SetSuspendState).
 * POWER_SLEEP waits until the machine is awake again and returns whether
 * it slept; the others return at once. */
enum { POWER_NONE, POWER_SHUTDOWN, POWER_RESTART, POWER_SLEEP };
bool DesktopPowerRequest(int what);

/* Switch the screen to @w x @h (a mode the display driver lists) and lay
 * the desktop and its windows out again.  False: the mode is not
 * supported (nothing changed).  Takes the desktop lock. */
bool DesktopSetDisplayMode(int w, int h);
/* Make @w x @h the mode NovaOS returns to and boots in (saved in the
 * registry, where Windows keeps it: ...\Control\Video\...\DefaultSettings.*) */
void DesktopSaveDisplayMode(int w, int h);
/* At boot, before the desktop starts: switch every display to its saved
 * mode if the adapter has it, and place the other monitors where they
 * were arranged */
void DesktopRestoreDisplayMode(void);

/* The same for display @head (hal/display.h; 0 is the primary) */
bool DesktopSetHeadMode(int head, int w, int h);
void DesktopSaveHeadMode(int head, int w, int h);
/* Arrange: put monitor @i (>= 1) with its top left at (x, y) on the
 * virtual desktop (logical px; gdi.h GdiSetMonitorOrigin) and lay
 * everything out again; @save keeps it in the registry
 * (...\Video\{NovaOS-Display}\000N, Attach.RelativeX/Y).  False if it
 * had to go elsewhere (it would overlap, or touch no other monitor). */
bool DesktopSetMonitorOrigin(int i, int x, int y, bool save);
/* The DPI DPI-aware programs see on display @head: 96 or 192 (gdi.h
 * GdiSetMonitorDpi); programs get WM_NOVA_DPI, and user32 sends
 * WM_DPICHANGED to the windows whose DPI changed.  @save keeps it in the
 * registry (...\Video\{NovaOS-Display}\000N, LogPixels) for the next boot. */
void DesktopSetMonitorDpi(int head, int dpi, bool save);

/* Returns true if there is a usable framebuffer to draw on. */
bool DesktopAvailable(void);
