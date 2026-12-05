#pragma once

#include "../userland/programs/nova-wm/dock_glass.h"

/* The windowing headers and the rasterizer use separate ABI typedefs. */
typedef void *ShellGlassTheme;
__declspec(dllimport) unsigned long long __stdcall NovaThemeGeneration(void);
__declspec(dllimport) ShellGlassTheme __stdcall OpenThemeDataForDpi(
    void *, const unsigned short *, unsigned int);
__declspec(dllimport) long __stdcall CloseThemeData(ShellGlassTheme);
__declspec(dllimport) unsigned long __stdcall GetThemeSysColor(ShellGlassTheme, int);

static inline void PaintThemedShellGlass(GdiRect r, int radius)
{
    static ShellGlassTheme theme;
    static unsigned long long generation = ~0ull;
    static unsigned dpi;
    unsigned long long current = NovaThemeGeneration();
    unsigned current_dpi = 96 * GdiScale();
    if (current != generation || current_dpi != dpi) {
        if (theme) CloseThemeData(theme);
        theme = OpenThemeDataForDpi(NULL, L"WINDOW", current_dpi);
        generation = current;
        dpi = current_dpi;
    }
    GdiColor tint = theme ? (GdiColor)GetThemeSysColor(theme, 15 /* COLOR_3DFACE */) : GLASS_TINT;
    GdiColor edge = theme ? (GdiColor)GetThemeSysColor(theme, 16 /* COLOR_3DSHADOW */) : GDI_WHITE;
    PaintShellGlass(r, radius, 6, tint, edge, 80);
}
