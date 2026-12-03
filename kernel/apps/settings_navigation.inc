static GdiRect intersection(GdiRect a, GdiRect b)
{
    int x = a.x > b.x ? a.x : b.x, y = a.y > b.y ? a.y : b.y;
    int x1 = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    int y1 = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    return SETTINGS_RECT(x, y, x1 > x ? x1 - x : 0, y1 > y ? y1 - y : 0);
}

void SettingsPaintSidebar(const NovaWmSettingsNavigation *nav, GdiRect c, const SettingsFrame *f)
{
    GdiFillRect(SETTINGS_RECT(c.x, c.y, f->side, c.h), UI_PANEL);
    GdiFillRect(SETTINGS_RECT(c.x + f->side - 1, c.y, 1, c.h), UI_LINE);
    if (!f->slim) {
        GdiTextLarge(c.x + 20, c.y + 16, "Settings", UI_TEXT);
        GdiRect b = SETTINGS_RECT(c.x + 12, c.y + SETTINGS_FIND_Y, f->side - 24, SETTINGS_FIND_H);
        GdiRoundRect(b, 6, UI_BG, GDI_TRANSPARENT);
        GdiRoundBorderAlpha(b, 6, nav->find ? UI_ACCENT : GDI_WHITE, nav->find ? 200 : 30);
        AppDrawGlyph(GL_SEARCH, b.x + b.w - 26, b.y + 8, 16, UI_TEXT2);
        int ty = b.y + (b.h - GDI_FONT_H) / 2;
        if (nav->query[0] || nav->find) GdiTextT(b.x + 10, ty, nav->query, UI_TEXT);
        else GdiTextT(b.x + 10, ty, "Find a setting", UI_TEXT3);
        if (nav->find) GdiFillRect(SETTINGS_RECT(b.x + 10 + GdiTextW(nav->query) + 1, b.y + 7, 2, b.h - 14), UI_ACCENT);
    }

    int top = SettingsNavTop(f);
    GdiRect old = GdiClipRect(), list = SETTINGS_RECT(c.x, c.y + top, f->side - 1, c.h - top);
    if (GdiInClip(list)) {
        GdiSetClip(intersection(old, list));
        for (unsigned i = 0; i < nav->count; i++) {
            const NovaWmSettingsNavRow *row = &nav->rows[i];
            int y = c.y + top + (int)i * SETTINGS_ITEM_H - nav->bar.pos;
            bool on = row->current != 0;
            if (on) {
                GdiRoundRect(SETTINGS_RECT(c.x + 8, y, f->side - 16, SETTINGS_ITEM_H - 4), 4, UI_HOVER, GDI_TRANSPARENT);
                GdiRoundRect(SETTINGS_RECT(c.x + 8, y + 9, 3, 14), 1, UI_ACCENT, GDI_TRANSPARENT);
            }
            AppDrawGlyph((Glyph)row->glyph, f->slim ? c.x + (f->side - 16) / 2 : c.x + 22,
                         y + 8, 16, on ? UI_TEXT : UI_TEXT2);
            if (!f->slim) GdiTextT(c.x + 48, y + 8, row->label, on ? UI_TEXT : UI_TEXT2);
        }
        if (!nav->count) GdiTextT(c.x + 20, c.y + top + 8, "No results", UI_TEXT3);
        GdiSetClip(old);
    }
    UiPaintScrollbar(&nav->bar, c);
}
