/*
 * wallpaper.h — the desktop's picture wallpaper and the wallpaper folder
 *
 * Wallpapers are PNG files in C:\Windows\Web\Wallpaper, which NovaOS
 * ships beside the kernel (\EFI\NOVA\Files, fs/bootfiles.h), never inside
 * it; a user adds more from Settings > Personalization
 * (userland/programs/novasettings.c), which copies a picture there.  The Aurora theme draws the chosen picture (by default
 * Aurora-Sunrise.png), filling the screen; HKCU\Control Panel\Desktop's
 * Wallpaper value remembers it, as on Windows.
 *
 * Decoding a picture takes a while, so it runs on a thread of its own
 * ("wallpaper"), which also makes the accounts' small pictures; the
 * desktop draws the new picture once it is ready.
 */

#pragma once

#include "../include/types.h"
#include "../gdi/gdi.h"
#include "../fs/ramfs.h"
#include "../um/um.h"

/* NovaOS's own personalization choices: Theme (a theme's name), IconSet
 * (a folder of C:\Windows\Web\Icons, "" for the built-in drawings) */
#define PERSONALIZE_KEY    "User\\" UM_USER_SID "\\Software\\NovaOS\\Personalization"

#define WALLPAPER_DIR      "\\Windows\\Web\\Wallpaper"
#define WALLPAPER_DEFAULT  WALLPAPER_DIR "\\Aurora-Sunrise.png"

/* At startup: the saved choice, decoded before the first frame */
void WallpaperInit(void);
/* Draw the picture to fill @r (cropped to keep its shape); false while
 * there is none (the caller draws the procedural sunrise).  Desktop thread. */
bool WallpaperDraw(GdiRect r);
/* A new picture or thumbnail finished decoding since the last call (the
 * desktop then redraws its background) */
bool WallpaperChanged(void);

/* Choose the picture at C: path @path ("\Windows\Web\Wallpaper\Beam.png")
 * and remember it */
void WallpaperSet(const char *path);

/* Draw @f's thumbnail in @r (cropped), or false while it is being made
 * (it is queued): the accounts' pictures.  File-system lock held. */
bool WallpaperDrawThumb(RamNode *f, GdiRect r);
