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

static inline GdiRect NetworkPromptYes(GdiRect c)
{
    return RECT(c.x + 16, c.y + c.h - 44, (c.w - 40) / 2, 30);
}

static inline GdiRect NetworkPromptNo(GdiRect c)
{
    return RECT(c.x + 24 + (c.w - 40) / 2, c.y + c.h - 44, (c.w - 40) / 2, 30);
}

static inline void PaintNetworkPrompt(GdiRect c, const char *network)
{
    GdiTextBold(c.x + 16, c.y + 12, network[0] ? network : "Network", UI_TEXT);
    GdiTextT(c.x + 16, c.y + 38, "Do you want to allow your PC to be", UI_TEXT);
    GdiTextT(c.x + 16, c.y + 56, "discoverable by other PCs and devices", UI_TEXT);
    GdiTextT(c.x + 16, c.y + 74, "on this network?", UI_TEXT);
    GdiTextT(c.x + 16, c.y + 98, "Yes on your home and work networks,", UI_TEXT3);
    GdiTextT(c.x + 16, c.y + 114, "not on public ones.", UI_TEXT3);
    UiPaintButton(NetworkPromptYes(c), "Yes", true);
    UiPaintButton(NetworkPromptNo(c), "No", false);
}
