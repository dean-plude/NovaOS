#pragma once

#include "../../../include/nova_shell_style.h"

#define DOCK_PANEL_SHADOW 14

static inline void PaintDockGlass(GdiRect r, bool aurora, GdiColor tint,
                                 GdiColor edge, unsigned edge_alpha)
{
    GdiDropShadowAround(RECT(r.x, r.y + 4, r.w, r.h), 16, DOCK_PANEL_SHADOW, 48, r, 16);
    GdiBackdrop(r, 16, aurora ? 12 : 6, tint, 102);
    GdiRoundBorderAlpha(r, 16, edge, edge_alpha);
}
