/* Shared Wi-Fi page geometry and contents. */
GdiRect SettingsWifiRefresh(int x, int y, int w)
{
    return SETTINGS_RECT(x + w - 16 - 96, y + 20, 96, 32);
}

GdiRect SettingsWifiDisconnect(int x, int y, int w)
{
    return SETTINGS_RECT(x + w - 16 - 96 - 12 - 120, y + 20, 120, 32);
}

static int wifi_form_height(bool enterprise)
{
    return SETTINGS_WIFI_FORM_H + (enterprise ? SETTINGS_WIFI_FIELD_H : 0);
}

int SettingsWifiRowY(int y, int row, int selected, bool enterprise)
{
    return y + 88 + row * SETTINGS_WIFI_ROW_H +
           (selected >= 0 && row > selected ? wifi_form_height(enterprise) : 0);
}

GdiRect SettingsWifiUser(int x, int row_y, int w)
{
    return SETTINGS_RECT(x + 16, row_y + SETTINGS_WIFI_ROW_H - 4, w - 32 - 112, 32);
}

GdiRect SettingsWifiKey(int x, int row_y, int w, bool enterprise)
{
    GdiRect r = SettingsWifiUser(x, row_y, w);
    if (enterprise) r.y += SETTINGS_WIFI_FIELD_H;
    return r;
}

GdiRect SettingsWifiConnect(int x, int row_y, int w, bool enterprise)
{
    GdiRect r = SettingsWifiKey(x, row_y, w, enterprise);
    return SETTINGS_RECT(x + w - 16 - 100, r.y, 100, 32);
}

static bool wifi_selected_enterprise(const NovaWmSettingsWifiInfo *p)
{
    return p->selected >= 0 && (p->rows[p->selected].flags & NOVA_WM_WIFI_ROW_ENTERPRISE);
}

static int wifi_footer_y(const NovaWmSettingsWifiInfo *p, bool enterprise)
{
    return p->count ? SettingsWifiRowY(0, (int)p->count, p->selected, enterprise) + 4 : 120;
}

int SettingsWifiBodyHeight(const NovaWmSettingsWifiInfo *p)
{
    if (!(p->flags & NOVA_WM_WIFI_HAVE)) return 88 + GDI_FONT_H;
    if (!p->count && !p->note[0]) return 96 + GDI_FONT_H;
    return wifi_footer_y(p, wifi_selected_enterprise(p)) + (p->more[0] ? 24 : 0) + (p->note[0] ? 24 : 0);
}

static void paint_wifi_bars(int x, int y, UINT32 quality)
{
    for (int i = 0; i < 4; ++i) {
        int h = 5 + i * 4;
        bool on = quality > (UINT32)(i * 25);
        GdiFillRect(SETTINGS_RECT(x + i * 6, y + 18 - h, 4, h), on ? UI_TEXT : UI_LINE);
    }
}

static void paint_wifi_field(GdiRect r, const char *text, const char *hint, bool focus)
{
    GdiRoundRect(r, 6, UI_BG, GDI_TRANSPARENT);
    GdiRoundBorderAlpha(r, 6, UI_ACCENT, focus ? 200 : 80);
    GdiTextT(r.x + 10, r.y + (r.h - GDI_FONT_H) / 2, text[0] ? text : hint, text[0] ? UI_TEXT : UI_TEXT2);
    if (focus) GdiFillRect(SETTINGS_RECT(r.x + 10 + GdiTextW(text) + 1, r.y + 7, 2, r.h - 14), UI_ACCENT);
}

int SettingsPaintWifi(const NovaWmSettingsWifiInfo *p, int x, int y, int w)
{
    bool have = p->flags & NOVA_WM_WIFI_HAVE, connected = p->flags & NOVA_WM_WIFI_CONNECTED;
    GdiRoundRect(SETTINGS_RECT(x, y, w, 72), 8, UI_CARD, GDI_TRANSPARENT);
    GdiTextBold(x + 16, y + 14, p->adapter, UI_TEXT);
    GdiColor dot = !have ? GDI_C(0xD0, 0x40, 0x40) : connected ? GDI_C(0x2E, 0xB8, 0x5C) : GDI_C(0xE8, 0xA8, 0x20);
    GdiRoundRect(SETTINGS_RECT(x + 16, y + 44, 10, 10), 5, dot, GDI_TRANSPARENT);
    GdiTextT(x + 34, y + 40, p->state, UI_TEXT2);
    if (!have) {
        GdiTextT(x, y + 88, "Wi-Fi needs a wireless adapter with a Windows driver (Device Manager lists the "
                            "devices found).", UI_TEXT2);
        return y + SettingsWifiBodyHeight(p);
    }
    UiPaintButton(SettingsWifiRefresh(x, y, w), "Refresh", false);
    if (connected) UiPaintButton(SettingsWifiDisconnect(x, y, w), "Disconnect", false);
    if (!p->count) {
        GdiTextT(x, y + 96, p->flags & NOVA_WM_WIFI_SCANNED ? "No networks in range." : "Looking for networks...", UI_TEXT2);
        if (!p->note[0]) return y + SettingsWifiBodyHeight(p);
    }
    bool enterprise = wifi_selected_enterprise(p), user_focus = p->flags & NOVA_WM_WIFI_USER_FOCUS;
    for (unsigned i = 0; i < p->count; ++i) {
        const NovaWmSettingsWifiRow *r = &p->rows[i];
        bool selected = (int)i == p->selected;
        int ry = SettingsWifiRowY(y, (int)i, p->selected, enterprise);
        int row_h = SETTINGS_WIFI_ROW_H - 8 + (selected ? wifi_form_height(enterprise) : 0);
        GdiRect card = SETTINGS_RECT(x, ry, w, row_h);
        if (selected) settings_quick_link_fill(card, NOVA_QUICK_LINK_OPACITY, UI_BG);
        else GdiRoundRect(card, 8, UI_CARD, GDI_TRANSPARENT);
        paint_wifi_bars(x + 16, ry + 12, r->quality);
        GdiTextBold(x + 52, ry + 6, r->name, UI_TEXT);
        GdiTextT(x + 52, ry + 26, r->detail, UI_TEXT2);
        if (!selected || (r->flags & NOVA_WM_WIFI_ROW_CONNECTED)) continue;
        if (enterprise) paint_wifi_field(SettingsWifiUser(x, ry, w), p->user, "User name", user_focus);
        if (r->flags & NOVA_WM_WIFI_ROW_SECURE) {
            char dots[65];
            unsigned n = p->masked_length < sizeof(dots) ? p->masked_length : sizeof(dots) - 1;
            for (unsigned j = 0; j < n; ++j) dots[j] = '*';
            dots[n] = '\0';
            const char *hint = !enterprise ? "Network security key" : (p->flags & NOVA_WM_WIFI_CERTIFICATE)
                               ? "Password (none: sign in with your certificate)" : "Password";
            paint_wifi_field(SettingsWifiKey(x, ry, w, enterprise), dots, hint, !enterprise || !user_focus);
        }
        UiPaintButton(SettingsWifiConnect(x, ry, w, enterprise), "Connect", true);
    }
    int ny = y + wifi_footer_y(p, enterprise);
    if (p->more[0]) { GdiTextT(x + 16, ny, p->more, UI_TEXT2); ny += 24; }
    if (p->note[0]) { GdiTextT(x, ny, p->note, GDI_C(0xE0, 0x60, 0x60)); ny += 24; }
    return ny;
}
