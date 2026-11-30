/*
 * desktop.h — NovaOS desktop shell (Explorer-style)
 *
 * Draws the NovaOS desktop on top of the window manager:
 *
 *   - the Aurora sunrise wallpaper, with a procedural fallback, or waves
 *   - an Aurora sidebar, top search and live calendar at 900x640 or larger
 *   - desktop icons (This PC, folders, NetSurf) with right-click menus
 *   - a floating dock: Start, search, pinned apps, a button for every
 *     other program window, tooltips and a clock
 *   - a Start menu with live search over apps, programs, settings and
 *     files, pinned apps, installed programs, recent items and power
 *   - an Alt+Tab switcher and Win-key shortcuts
 *
 * The shell registers itself with the WM as the background + overlay
 * layers, so WmComposite() produces the complete scene.
 */

#pragma once

#include "../include/types.h"
#include "../gdi/gdi.h"
#include "../../include/nova_wm_dock.h"
#include "../../include/nova_wm_context_menu.h"
#include "../../include/nova_wm_switcher.h"
#include "../../include/nova_wm_start_search.h"
#include "../../include/nova_wm_start_home.h"
#include "../../include/nova_wm_wallpaper.h"
#include "../../include/nova_wm_workspace.h"

/* Initialize the shell and register its layers with the window manager.
 * Must be called after WmInitialize() and GdiInitialize(). */
void DesktopInitialize(void);

/* Render exactly one composited frame (wallpaper + windows + shell). */
void DesktopRender(void);

/* Window-manager + shell event loop; runs as the 'desktop' kernel thread.
 * Polls PS/2 input, drives the cursor, and recomposites on change. */
void DesktopRun(void *arg);

/* Save drive C: and restart the PC */
void DesktopRestart(void);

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
void DesktopClockChanged(void);           /* the time zone changed (ke/timezone.c) */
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

/* Toggle the Start menu open/closed. */
void DesktopToggleStart(void);

/* Returns true if the shell has a usable framebuffer to draw on. */
bool DesktopAvailable(void);

/* The shell may draw over @r (logical): the Start menu, a menu or Alt+Tab
 * is open, or @r reaches the dock (or its tooltips).  Desktop lock. */
bool DesktopOverlayCovers(GdiRect r);

/* Read the tray without mutating shell layout or input state. False means
 * the ordinary overlay must still paint its tray in legacy order.
 * Call with the desktop lock and the primary target's logical DPI.
 * On failure, the output is untouched. */
bool DesktopDescribeTrayPaint(NovaWmTrayPaint *out);
/* The ordinary overlay, with tray hit regions registered in legacy order.
 * Only for a validated frame that already painted the same tray snapshot. */
void DesktopOverlayWithReplayedTray(void);

/* Read the ordinary dock without mutating hit or layout state, with the
 * desktop lock and primary raster scale. False leaves the output untouched. */
bool DesktopDescribeDockPaint(NovaWmDockPaint *out);
/* The caller validates the same scene lease and provides a square buffer
 * of (NOVA_WM_DOCK_ICON_SIDE * scale) device pixels. */
bool DesktopCopyDockIcon(unsigned index, int scale, UINT32 *pixels);
/* Invoke for a validated frame after the whole dock and tray were replayed. */
void DesktopOverlayWithReplayedDock(void);

/* Capture ordinary search and its initials-avatar footer under the desktop
 * lock and primary raster scale. An installed avatar keeps Start native. */
bool DesktopCopyStartAccountPicture(UINT32 *pixels);
bool DesktopDescribeStartSearchPaint(NovaWmStartSearchPaint *out);
bool DesktopDescribeStartHomePaint(NovaWmStartHomePaint *out);
bool DesktopCopyStartHomeIcon(unsigned index, int scale, UINT32 *pixels);
bool DesktopCopyStartResultIcon(unsigned index, int scale, UINT32 *pixels);
/* A paired dock snapshot can only follow a validated Start search replay.
 * Its item ARGB copy has the same scene-lease requirements as the dock. */
bool DesktopDescribeDockPaintAfterStart(NovaWmDockPaint *out);
bool DesktopCopyDockIconAfterStart(unsigned index, int scale, UINT32 *pixels);
void DesktopOverlayWithReplayedStart(bool dock_replayed);

/* Capture the visible ordinary Alt+Tab overlay under the desktop lock and
 * the primary target's logical DPI. Replay after the other shell overlays.
 * On failure, the output is untouched. */
bool DesktopDescribeSwitcherPaint(NovaWmSwitcherPaint *out);

/* Alt+Tab on the ordinary overlay, paired with the dock that precedes it.
 * Capture and copy with the desktop and filesystem locks held. */
bool DesktopDescribeSwitcherScenePaint(NovaWmSwitcherScenePaint *out);
bool DesktopCopySwitcherIcon(unsigned index, int scale, UINT32 *pixels);
bool DesktopDescribeDockPaintBeforeSwitcher(NovaWmDockPaint *out);
bool DesktopCopyDockIconBeforeSwitcher(unsigned index, int scale, UINT32 *pixels);
void DesktopOverlayWithReplayedSwitcher(void);
void DesktopOverlayWithReplayedContextMenu(void);
bool DesktopDescribeContextMenuPaint(NovaWmContextMenuPaint *out);
bool DesktopDescribeDockPaintBeforeContextMenu(NovaWmDockPaint *out);
bool DesktopCopyDockIconBeforeContextMenu(unsigned index, int scale, UINT32 *pixels);

/* Read-only ordinary wallpaper source, with the desktop lock held. A
 * broker must bind this to its separate live scene/background lease. */
bool DesktopDescribeWallpaperPaint(NovaWmWallpaperPaint *out);
bool DesktopCopyWallpaperPixels(const NovaWmWallpaperPaint *expected, size_t offset, void *out, size_t bytes);

/* Primary-head workspace: call with desktop and filesystem locks held and
 * a live ordinary scene/session. Capture and icon reads leave hits intact.
 * Commit only after validating that the same background was accepted. */
bool DesktopDescribeWorkspacePaint(uint32_t scale, NovaWmWorkspacePaint *out);
bool DesktopCopyWorkspaceIcon(unsigned asset, uint32_t scale, UINT32 *pixels);
bool DesktopCommitWorkspacePaint(void);

/* Wallpaper / colour themes (Settings > Personalization) */
int         DesktopThemeCount(void);
const char *DesktopThemeName(int i);
int         DesktopTheme(void);
bool        DesktopAurora(void);          /* native apps may adapt to the Aurora palette */
void        DesktopSetTheme(int i);
/* Draw the picture at C: path @path (a PNG, wallpaper.h) as the wallpaper:
 * the Aurora theme with it in place of the city */
void        DesktopSetPicture(const char *path);
/* A miniature of theme @i's wallpaper in @r */
void        DesktopDrawThemePreview(int i, GdiRect r);
