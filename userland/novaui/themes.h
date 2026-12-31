/*
 * themes.h — the desktop's colour themes: their names and the scenes they
 *            draw behind the windows, in any rectangle
 *
 * The desktop (novashell.exe) draws the chosen one, the Aurora theme with
 * the wallpaper picture in place of its scene, and Settings a small one of
 * each.  Part of novaui.dll (novaui.h includes this).
 */
#pragma once

#include "../../kernel/include/types.h"
#include "../../kernel/gdi/gdi.h"

#define THEME_AURORA 3                   /* the one a wallpaper picture belongs to; the first choice */
/* ... and what is laid over its picture or scene */
#define THEME_PICTURE_TINT  GDI_C(7, 11, 24)
#define THEME_PICTURE_SHADE 48

int         ThemeCount(void);
const char *ThemeName(int i);            /* "" past the end */
/* Theme @i's scene, filling @r */
void        ThemeDraw(int i, GdiRect r);
