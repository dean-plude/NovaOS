/* Stock draw-only bodies and control geometry shared with the WM peer. */
#pragma once

#include "ui_button.h"

static inline GdiRect PlaceholderOk(GdiRect c)
{
    return RECT(c.x + c.w - 112, c.y + c.h - 48, 96, 32);
}

static inline void PaintPlaceholderText(GdiRect c, const char *title)
{
    GdiTextBold(c.x + 92, c.y + 26, title, UI_TEXT);
    GdiTextT(c.x + 92, c.y + 48, "isn't available on NovaOS yet.", UI_TEXT2);
    GdiTextT(c.x + 92, c.y + 70, "NovaOS runs Windows programs from C:\\Programs,", UI_TEXT3);
    GdiTextT(c.x + 92, c.y + 88, "but this one isn't installed.", UI_TEXT3);
    UiPaintButton(PlaceholderOk(c), "OK", true);
}

#include "network_prompt_view.h"
