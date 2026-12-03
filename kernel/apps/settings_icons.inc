/* Shared Personalization controls and Icons page geometry. */
void SettingsPaintPersonalizationTab(GdiRect r, unsigned index, bool active)
{
    GdiRoundRect(r, 6, active ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
    GdiTextCenter(r.x, r.y + 8, r.w, index ? "Icons" : "Background", active ? GDI_WHITE : UI_TEXT);
}

void SettingsPaintPersonalizationCard(GdiRect r, bool active)
{
#ifdef NOVA_SETTINGS_ICON_WIN32
    background_card(r, active);
#else
    GdiRoundRect(r, 8, UI_CARD, active ? UI_ACCENT : GDI_TRANSPARENT);
    if (active) GdiRoundRect(SETTINGS_RECT(r.x + 1, r.y + 1, r.w - 2, r.h - 2), 7, GDI_TRANSPARENT, UI_ACCENT);
#endif
}

void SettingsPaintBackgroundAddRow(int x, int y, int w, const char *name, const char *where)
{
    GdiRoundRect(SETTINGS_RECT(x, y, w, SETTINGS_BACKGROUND_ADD_ROW_H - 6), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, y + 11, name, UI_TEXT);
    GdiRect b = SettingsBackgroundAddButton(x, y, w);
    int ww = GdiTextW(where);
    if (x + 16 + GdiTextW(name) + 24 < b.x - 16 - ww)
        GdiTextT(b.x - 16 - ww, y + 11, where, UI_TEXT2);
    UiPaintButton(b, "Add", true);
}

enum { ICON_SET_CARD_H = 76, ICON_SET_CARD_STEP = ICON_SET_CARD_H + 10, ICON_SET_HEAD_H = 26 };

GdiRect SettingsIconsCardRect(int x, int y, int w, unsigned index)
{
    return SETTINGS_RECT(x, y + ICON_SET_HEAD_H + (int)index * ICON_SET_CARD_STEP, w, ICON_SET_CARD_H);
}

GdiRect SettingsIconsPreviewRect(GdiRect card, unsigned index)
{
    return SETTINGS_RECT(card.x + 160 + (int)index * 56, card.y + 14,
                NOVA_WM_SETTINGS_ICONS_SIDE, NOVA_WM_SETTINGS_ICONS_SIDE);
}

int SettingsIconsAddY(int y, unsigned sets)
{
    return y + ICON_SET_HEAD_H + (int)sets * ICON_SET_CARD_STEP + 12 + ICON_SET_HEAD_H;
}

int SettingsIconsBodyHeight(unsigned sets, unsigned candidates)
{
    return SETTINGS_DISPLAY_CHIP_H + 16 + SettingsIconsAddY(0, sets) +
           (candidates ? (int)candidates * SETTINGS_BACKGROUND_ADD_ROW_H : 46);
}

void SettingsPaintIconsHeader(int x, int y)
{
    GdiTextBold(x, y, "Icon set", UI_TEXT);
    GdiTextT(x + 80, y, "Apps, folders and files  -  C:\\Windows\\Web\\Icons", UI_TEXT2);
}

void SettingsPaintIconsCard(GdiRect r, const char *name, bool active)
{
    SettingsPaintPersonalizationCard(r, active);
    GdiTextBold(r.x + 16, r.y + 12, name, UI_TEXT);
    if (active) GdiTextT(r.x + 16, r.y + 36, "Active", UI_ACCENT);
}

void SettingsPaintIconsAddHeading(int x, int y, bool empty)
{
    GdiTextBold(x, y - ICON_SET_HEAD_H, "Add an icon set", UI_TEXT);
    if (!empty) return;
    GdiTextT(x, y, "Save a folder of icons (terminal.ico, folder.ico, this-pc.ico, ...) in Downloads,", UI_TEXT2);
    GdiTextT(x, y + 20, "Documents, Desktop or Pictures to add it here.  docs/design/brand lists the names.", UI_TEXT2);
}
