/*
 * themes.h — the desktop's colour themes: their names and the scenes they
 *            draw behind the windows, in any rectangle
 *
 * The desktop draws the chosen one (the Aurora theme with the wallpaper
 * picture in place of its scene, wallpaper.h), and Settings a small one of
 * each (userland/programs/novasettings.json compiles this file too, until
 * the desktop has left the kernel: docs/design/small-kernel.md).  Only the
 * GDI is needed.
 */
#pragma once

#include "../include/types.h"
#include "../gdi/gdi.h"

#define THEME_AURORA 3                   /* the one a wallpaper picture belongs to; the first choice */
/* ... and what is laid over its picture or scene */
#define THEME_PICTURE_TINT  GDI_C(7, 11, 24)
#define THEME_PICTURE_SHADE 48

int         ThemeCount(void);
const char *ThemeName(int i);            /* "" past the end */
/* Theme @i's scene, filling @r */
void        ThemeDraw(int i, GdiRect r);
