#pragma once

#include "../../../include/nova_shell_style.h"
#include "../../../include/nova_shell_glass.h"

#define DOCK_PANEL_SHADOW 14

static inline void PaintShellGlass(GdiRect r, int radius, int blur, GdiColor tint,
                                   GdiColor edge, unsigned edge_alpha)
{
    GdiDropShadowAround(RECT(r.x, r.y + 4, r.w, r.h), radius, DOCK_PANEL_SHADOW, 48, r, radius);
    GdiBackdrop(r, radius, blur, tint, NOVA_SHELL_GLASS_OPACITY);
    GdiRoundBorderAlpha(r, radius, edge, edge_alpha);
}
