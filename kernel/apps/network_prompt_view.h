/* Stock network discovery prompt geometry and client body. */
#pragma once

#ifndef NETWORK_PROMPT_RECT
#define NETWORK_PROMPT_RECT RECT
#endif

#define NETWORK_PROMPT_WIDTH 360
#define NETWORK_PROMPT_HEIGHT 176

static inline GdiRect NetworkPromptYes(GdiRect c)
{
    return NETWORK_PROMPT_RECT(c.x + 16, c.y + c.h - 44, (c.w - 40) / 2, 30);
}

static inline GdiRect NetworkPromptNo(GdiRect c)
{
    return NETWORK_PROMPT_RECT(c.x + 24 + (c.w - 40) / 2, c.y + c.h - 44, (c.w - 40) / 2, 30);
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
