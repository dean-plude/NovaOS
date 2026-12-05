/* Shared Installed apps geometry and painting. */
GdiRect SettingsAppsUninstallButton(int x, int y, int w, int row)
{
    return RECT(x + w - 16 - 104, y + row * SETTINGS_APPS_ROW_H + 14, 104, 32);
}

GdiRect SettingsAppsCancelButton(int x, int y, int w, int row)
{
    return RECT(x + w - 16 - 104 - 10 - 88, y + row * SETTINGS_APPS_ROW_H + 14, 88, 32);
}

static int apps_note_y(unsigned total)
{
    return SETTINGS_APPS_INTRO_H + (total ? (int)total * SETTINGS_APPS_ROW_H : SETTINGS_APPS_NOTE_H);
}

int SettingsAppsBodyHeight(unsigned total, bool note)
{
    return apps_note_y(total) + (note ? SETTINGS_APPS_NOTE_H : 0);
}

void SettingsAppsVisibleRows(unsigned total, int top, int bottom, uint32_t *first, uint32_t *count)
{
    unsigned begin = 0;
    for (; begin < total; ++begin)
        if (SETTINGS_APPS_INTRO_H + (int)(begin + 1) * SETTINGS_APPS_ROW_H - 8 > top) break;
    unsigned end = begin;
    for (; end < total; ++end)
        if (SETTINGS_APPS_INTRO_H + (int)end * SETTINGS_APPS_ROW_H >= bottom) break;
    *first = begin;
    *count = end - begin;
}

bool SettingsAppsNoteVisible(unsigned total, int top, int bottom)
{
    int y = apps_note_y(total);
    return y < bottom && y + SETTINGS_APPS_NOTE_H > top;
}

void SettingsPaintAppsIntro(int x, int y)
{
    GdiTextT(x, y, "Apps installed from app packages (.msix, .appx) for this account.", UI_TEXT2);
}

void SettingsPaintAppsRow(const NovaWmSettingsAppsRow *row, int x, int y, int w, int index,
                          void (*icon)(void *, int, int), void *context)
{
    int ry = y + index * SETTINGS_APPS_ROW_H;
    GdiRect card = RECT(x, ry, w, SETTINGS_APPS_ROW_H - 8);
    if (row->flags & NOVA_WM_SETTINGS_APP_SELECTED)
        settings_quick_link_fill(card, NOVA_QUICK_LINK_OPACITY, UI_BG);
    else GdiRoundRect(card, 8, UI_CARD, GDI_TRANSPARENT);
    icon(context, x + 14, ry + 12);
    GdiTextBold(x + 58, ry + 10, row->name, UI_TEXT);
    bool confirm = !!(row->flags & NOVA_WM_SETTINGS_APP_CONFIRM);
    GdiTextT(x + 58, ry + 32, confirm ? "This app and its info will be uninstalled." : row->detail, UI_TEXT2);
    if (row->flags & NOVA_WM_SETTINGS_APP_RUNNING) return;
    if (confirm) UiPaintButton(SettingsAppsCancelButton(x, y, w, index), "Cancel", false);
    UiPaintButton(SettingsAppsUninstallButton(x, y, w, index), "Uninstall", confirm);
}

int SettingsPaintAppsFooter(unsigned total, const char *note, int x, int y)
{
    int bottom = y + apps_note_y(total);
    if (!total) GdiTextT(x, y + SETTINGS_APPS_INTRO_H + 8, "No apps are installed from packages.", UI_TEXT2);
    if (note[0]) {
        GdiTextT(x, bottom + 8, note, UI_TEXT2);
        bottom += SETTINGS_APPS_NOTE_H;
    }
    return bottom;
}
