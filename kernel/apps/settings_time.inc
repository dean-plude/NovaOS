/* Shared Time & language geometry, locale choices and painter. */
static const SettingsTimeFormat g_time_formats[] = {
    { "en-US", "English (United States)" }, { "en-GB", "English (United Kingdom)" },
    { "de-DE", "German (Germany)" },        { "fr-FR", "French (France)" },
    { "es-ES", "Spanish (Spain)" },         { "it-IT", "Italian (Italy)" },
    { "nl-NL", "Dutch (Netherlands)" },     { "pt-BR", "Portuguese (Brazil)" },
    { "pl-PL", "Polish (Poland)" },         { "sv-SE", "Swedish (Sweden)" },
    { "ru-RU", "Russian (Russia)" },        { "tr-TR", "Turkish (Turkey)" },
    { "ja-JP", "Japanese (Japan)" },        { "zh-CN", "Chinese (China)" },
    { "ko-KR", "Korean (Korea)" },
};
_Static_assert(sizeof(g_time_formats) / sizeof(g_time_formats[0]) == NOVA_WM_SETTINGS_TIME_FORMATS,
               "Settings time formats capacity");

const SettingsTimeFormat *SettingsTimeFormatAt(unsigned index)
{
    return index < NOVA_WM_SETTINGS_TIME_FORMATS ? &g_time_formats[index] : NULL;
}

int SettingsTimeColumns(int width)
{
    int columns = (width + SETTINGS_DISPLAY_CHIP_GAP) /
                  (SETTINGS_TIME_CHIP_W + SETTINGS_DISPLAY_CHIP_GAP);
    return columns < 1 ? 1 : columns;
}

GdiRect SettingsTimeChangeButton(int x, int y, int width)
{
    return SETTINGS_RECT(x + width - 8 - 96, y + 6, 96, 32);
}

int SettingsTimeBodyHeight(int width)
{
    int columns = SettingsTimeColumns(width);
    int rows = (NOVA_WM_SETTINGS_TIME_FORMATS + columns - 1) / columns;
    return SETTINGS_TIME_FORMATS_Y + rows * (SETTINGS_DISPLAY_CHIP_H + SETTINGS_DISPLAY_CHIP_GAP) + 10 + GDI_FONT_H;
}

static void paint_time_row(int x, int y, int w, const char *label, const char *value)
{
    GdiRoundRect(SETTINGS_RECT(x, y, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, y + 14, label, UI_TEXT);
    GdiRect button = SettingsTimeChangeButton(x, y, w);
    GdiTextT(button.x - 16 - GdiTextW(value), y + 14, value, UI_TEXT2);
    SETTINGS_TIME_BUTTON(button, "Change");
}

int SettingsPaintTimeInfo(const NovaWmSettingsTimeInfo *time, int x, int y, int w)
{
    GdiTextBold(x, y, "Region", UI_TEXT);
    SETTINGS_TIME_VALUE_ROW(x, y + 26, w, "Regional format", time->regional);
    GdiTextT(x, y + 76, "Dates, times, numbers and currency in programs started from now on", UI_TEXT2);
    paint_time_row(x, y + SETTINGS_TIME_ZONE_Y, w, "Time zone", time->zone);
    paint_time_row(x, y + SETTINGS_TIME_KEYBOARD_Y, w, "Keyboard", time->keyboard);
    GdiTextBold(x, y + SETTINGS_TIME_FORMATS_Y - 26, "Choose a format", UI_TEXT);

    int columns = SettingsTimeColumns(w);
    for (int i = 0; i < NOVA_WM_SETTINGS_TIME_FORMATS; ++i) {
        int cx = x + (i % columns) * (SETTINGS_TIME_CHIP_W + SETTINGS_DISPLAY_CHIP_GAP);
        int cy = y + SETTINGS_TIME_FORMATS_Y + (i / columns) * (SETTINGS_DISPLAY_CHIP_H + SETTINGS_DISPLAY_CHIP_GAP);
        bool active = time->active_format == (uint32_t)i + 1;
        GdiRoundRect(SETTINGS_RECT(cx, cy, SETTINGS_TIME_CHIP_W, SETTINGS_DISPLAY_CHIP_H), 6,
                     active ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
        GdiTextCenter(cx, cy + 8, SETTINGS_TIME_CHIP_W, g_time_formats[i].label, active ? GDI_WHITE : UI_TEXT);
    }
    int bottom = y + SettingsTimeBodyHeight(w);
    GdiTextT(x, bottom - GDI_FONT_H, "Other locales: intl NAME in the Terminal (intl /list shows them)", UI_TEXT2);
    return bottom;
}
