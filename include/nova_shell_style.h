/* Desktop shell colours and acrylic shared by the shell painters. */
#pragma once

#include "../kernel/gdi/gdi.h"

/* The shell's glass (Start menu, dock, tray): neutral dark acrylic that
 * blurs whatever is behind it, so it sits well on any wallpaper */
#define GLASS_TINT   GDI_C(0x1C, 0x1C, 0x20)
#define GLASS_ALPHA  200
#define GLASS_BLUR   18                 /* logical px */
#define GLASS_AURORA_BLUR 28
#define EDGE_ALPHA   40                 /* white hairline around glass */
#define SH_TEXT      GDI_C(0xF3, 0xF3, 0xF5)
#define SH_TEXT2     GDI_C(0xB0, 0xB0, 0xB8)
#define SH_LINE      GDI_C(0x4E, 0x4E, 0x56)
#define SH_FIELD     GDI_C(0x16, 0x16, 0x1A)
#define SH_SELECT    GDI_C(0x40, 0x40, 0x48)
#define HOVER_ALPHA  26                 /* white wash under the pointer */
#define TXT_LIGHT    GDI_C(0xFF, 0xFF, 0xFF)

static inline void ShellGlass(GdiRect r, int rad, bool aurora)
{
    GdiBackdrop(r, rad, aurora ? GLASS_AURORA_BLUR : GLASS_BLUR,
                aurora ? GDI_C(19, 25, 42) : GLASS_TINT,
                aurora ? 194 : GLASS_ALPHA);
    GdiRoundBorderAlpha(r, rad, GDI_WHITE, EDGE_ALPHA);
}

/* Dark popups (context menus, tooltips, Alt+Tab), as in Windows 11 */
#define POP_BG       GDI_C(0x2B, 0x2B, 0x2B)
#define POP_LINE     GDI_C(0x40, 0x40, 0x40)
#define POP_HOVER    GDI_C(0x3D, 0x3D, 0x3D)
#define POP_TEXT     GDI_C(0xF2, 0xF2, 0xF2)
#define POP_TEXT2    GDI_C(0xA8, 0xA8, 0xA8)
