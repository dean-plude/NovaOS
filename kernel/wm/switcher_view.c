/* Alt+Tab painter, after the desktop resolves the ordered cards and titles. */
#include "switcher_view.h"
#include "shell_style.h"

#define CARD_W SWITCHER_CARD_WIDTH
#define CARD_H 132
#define CARD_GAP 12
#define CARD_ICON NOVA_WM_SWITCHER_ICON_SIDE

void SwitcherPaint(const NovaWmSwitcherPaint *snapshot, SwitcherDrawIcon draw, void *context)
{
    if (!snapshot->count || snapshot->count > NOVA_WM_SWITCHER_MAX_CARDS) return;

    int n = (int)snapshot->count;
    int per_row = (snapshot->screen_width - 80) / (CARD_W + CARD_GAP);
    if (per_row < 1) per_row = 1;
    int cols = n < per_row ? n : per_row;
    int rows = (n + per_row - 1) / per_row;
    int pw = cols * (CARD_W + CARD_GAP) + CARD_GAP + 16;
    int ph = rows * (CARD_H + CARD_GAP) + CARD_GAP + 16;
    int px = (snapshot->screen_width - pw) / 2;
    int py = (snapshot->screen_height - ph) / 2 - 40;
    GdiDropShadow(RECT(px, py + 4, pw, ph), 12, 20, 90);
    GdiRoundRect(RECT(px, py, pw, ph), 12, GDI_C(0x20, 0x20, 0x20), POP_LINE);

    const GdiColor accent = GDI_C(0x60, 0xB8, 0xF8);
    for (int i = 0; i < n; i++) {
        const NovaWmSwitcherCard *card = &snapshot->cards[i];
        if (!card->window_id) continue;
        int x = px + 8 + CARD_GAP + (i % per_row) * (CARD_W + CARD_GAP);
        int y = py + 8 + CARD_GAP + (i / per_row) * (CARD_H + CARD_GAP);
        bool selected = (uint32_t)i == snapshot->selected;
        GdiRoundRect(RECT(x, y, CARD_W, CARD_H), 8,
                     selected ? GDI_C(0x3A, 0x3A, 0x3A) : POP_BG,
                     selected ? accent : POP_LINE);
        if (selected)
            GdiRoundRect(RECT(x - 2, y - 2, CARD_W + 4, CARD_H + 4), 10, GDI_TRANSPARENT, accent);
        if (draw)
            draw(context, card->window_id, RECT(x + (CARD_W - CARD_ICON) / 2, y + 22, CARD_ICON, CARD_ICON));
        GdiTextCenter(x, y + 84, CARD_W, card->title, POP_TEXT);
        if (card->flags & NOVA_WM_SWITCHER_MINIMIZED)
            GdiTextCenter(x, y + 104, CARD_W, "Minimized", POP_TEXT2);
    }
}
