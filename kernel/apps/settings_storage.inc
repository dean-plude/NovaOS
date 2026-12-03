int SettingsStorageFill(int width, UINT64 used, UINT64 total)
{
    int fill = total ? (int)((UINT64)width * used / total) : 0;
    return fill <= 0 ? 0 : fill < 8 ? 8 : fill;
}

static void storage_card(int x, int y, int w, const char *title, const char *detail, int fill)
{
    GdiRoundRect(SETTINGS_RECT(x, y, w, 92), 8, UI_CARD, GDI_TRANSPARENT);
    GdiTextBold(x + 16, y + 14, title, UI_TEXT);
    GdiTextT(x + 16, y + 38, detail, UI_TEXT2);
    GdiRoundRect(SETTINGS_RECT(x + 16, y + 66, w - 32, 8), 4, UI_HOVER, GDI_TRANSPARENT);
    if (fill > 0)
        GdiRoundRect(SETTINGS_RECT(x + 16, y + 66, fill, 8), 4, UI_ACCENT, GDI_TRANSPARENT);
}

int SettingsPaintStorage(const NovaWmSettingsStorageInfo *storage, int x, int y, int w)
{
    storage_card(x, y, w, "Memory (RAM)", storage->memory.text, (int)storage->memory.fill);
    storage_card(x, y + 108, w, "Local Disk (C:)", storage->disk_text, (int)storage->disk_fill);
    return y + SETTINGS_STORAGE_BODY_H;
}
