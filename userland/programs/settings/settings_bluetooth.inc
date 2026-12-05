/* Stock Bluetooth Settings geometry and painting. */
enum { BLUETOOTH_CARD_H = 72, BLUETOOTH_HEAD_GAP = 16, BLUETOOTH_TITLE_H = 28 };

GdiRect SettingsBluetoothAdd(int x, int y, int w)
{
    return SETTINGS_RECT(x + w - 16 - 120, y + 20, 120, 32);
}

GdiRect SettingsBluetoothButton(int x, int y, int w)
{
    return SETTINGS_RECT(x + w - 16 - 136, y, 136, 32);
}

static int bluetooth_nearby_heading(unsigned paired)
{
    int y = BLUETOOTH_CARD_H + BLUETOOTH_HEAD_GAP + BLUETOOTH_TITLE_H;
    return y + (paired ? (int)paired * SETTINGS_BLUETOOTH_ROW_H : BLUETOOTH_TITLE_H) + 8;
}

int SettingsBluetoothRowY(unsigned paired, unsigned index)
{
    return index < paired ?
           BLUETOOTH_CARD_H + BLUETOOTH_HEAD_GAP + BLUETOOTH_TITLE_H + (int)index * SETTINGS_BLUETOOTH_ROW_H :
           bluetooth_nearby_heading(paired) + BLUETOOTH_TITLE_H + (int)(index - paired) * SETTINGS_BLUETOOTH_ROW_H;
}

int SettingsBluetoothBodyHeight(const NovaWmSettingsBluetoothInfo *p)
{
    if (!(p->flags & NOVA_WM_BLUETOOTH_RADIO)) return BLUETOOTH_CARD_H + BLUETOOTH_HEAD_GAP + GDI_FONT_H;
    return SettingsBluetoothRowY(p->paired, p->count) +
           (p->count == p->paired ? BLUETOOTH_TITLE_H : 0) + (p->note[0] ? 28 : 0);
}

static void paint_bluetooth_row(const NovaWmSettingsBluetoothRow *r, int x, int y, int w)
{
    GdiRect card = SETTINGS_RECT(x, y, w, SETTINGS_BLUETOOTH_ROW_H - 8);
    if (r->flags & NOVA_WM_BLUETOOTH_ROW_SELECTED)
        settings_quick_link_fill(card, NOVA_QUICK_LINK_OPACITY, UI_BG);
    else GdiRoundRect(card, 8, UI_CARD, GDI_TRANSPARENT);
    AppDrawGlyph(GL_BLUETOOTH, x + 14, y + 12, 22, r->flags & NOVA_WM_BLUETOOTH_ROW_CONNECTED ? UI_ACCENT : UI_TEXT2);
    GdiTextBold(x + 52, y + 6, r->name, UI_TEXT);
    GdiTextT(x + 52, y + 26, r->detail, UI_TEXT2);
    if (r->button) {
        bool pair = r->button == NOVA_WM_BLUETOOTH_BUTTON_PAIR;
        UiPaintButton(SettingsBluetoothButton(x, y + SETTINGS_BLUETOOTH_BUTTON_Y, w),
                      pair ? "Pair" : "Remove device", pair);
    }
}

int SettingsPaintBluetooth(const NovaWmSettingsBluetoothInfo *p, int x, int y, int w)
{
    bool radio = p->flags & NOVA_WM_BLUETOOTH_RADIO;
    bool searching = p->flags & NOVA_WM_BLUETOOTH_SEARCHING;
    GdiRoundRect(SETTINGS_RECT(x, y, w, BLUETOOTH_CARD_H), 8, UI_CARD, GDI_TRANSPARENT);
    AppDrawGlyph(GL_BLUETOOTH, x + 14, y + 14, 22, radio ? UI_ACCENT : UI_TEXT3);
    GdiTextBold(x + 46, y + 14, "Bluetooth", UI_TEXT);
    GdiRoundRect(SETTINGS_RECT(x + 46, y + 44, 10, 10), 5,
                 radio ? GDI_C(0x2E, 0xB8, 0x5C) : GDI_C(0xD0, 0x40, 0x40), GDI_TRANSPARENT);
    GdiTextT(x + 64, y + 40, p->state, UI_TEXT2);
    int body_y = y + BLUETOOTH_CARD_H + BLUETOOTH_HEAD_GAP;
    int bottom = y + SettingsBluetoothBodyHeight(p);
    if (!radio) {
        GdiTextT(x, body_y, "Bluetooth needs a radio with a Windows driver, such as Intel's from the "
                             "Update Catalog (Device Manager lists the devices found).", UI_TEXT2);
        return bottom;
    }
    UiPaintButton(SettingsBluetoothAdd(x, y, w), searching ? "Searching..." : "Add device", true);
    GdiTextBold(x, body_y, "Paired devices", UI_TEXT);
    if (!p->paired) GdiTextT(x + 16, body_y + BLUETOOTH_TITLE_H, "No devices paired yet.", UI_TEXT2);
    for (unsigned i = 0; i < p->paired; ++i)
        paint_bluetooth_row(&p->rows[i], x, y + SettingsBluetoothRowY(p->paired, i), w);
    int nearby_y = y + bluetooth_nearby_heading(p->paired);
    GdiTextBold(x, nearby_y, "Devices in range", UI_TEXT);
    if (p->count == p->paired) {
        const char *status = searching || !(p->flags & NOVA_WM_BLUETOOTH_SCANNED) ? "Looking for devices..." :
                             "No other devices found. Make sure yours is on and ready to pair, then Add device.";
        GdiTextT(x + 16, nearby_y + BLUETOOTH_TITLE_H, status, UI_TEXT2);
    }
    for (unsigned i = p->paired; i < p->count; ++i)
        paint_bluetooth_row(&p->rows[i], x, y + SettingsBluetoothRowY(p->paired, i), w);
    if (p->note[0]) GdiTextT(x, bottom - 24, p->note, GDI_C(0xE0, 0x60, 0x60));
    return bottom;
}

