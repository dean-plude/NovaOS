/* Shared rendering for the desktop command-bar button. */
#pragma once

#include "palette.h"

static inline void UiPaintButton(GdiRect r, const char *label, bool primary)
{
    GdiRoundRect(r, 6, primary ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
    if (!primary) GdiRoundBorderAlpha(r, 6, GDI_WHITE, 18);
    GdiTextCenter(r.x, r.y + (r.h - GDI_FONT_H) / 2, r.w, label,
                  primary ? GDI_BLACK : UI_TEXT);
}
