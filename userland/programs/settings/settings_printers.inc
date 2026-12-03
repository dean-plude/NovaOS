/* Shared Printers geometry and painting. */
GdiRect SettingsPrinterRemove(int x, int y, int w, int i)  { return SETTINGS_RECT(x + w - 16 - 96, y + i * SETTINGS_PRINTER_ROW_H + 12, 96, 32); }
GdiRect SettingsPrinterDefault(int x, int y, int w, int i) { return SETTINGS_RECT(x + w - 16 - 96 - 12 - 136, y + i * SETTINGS_PRINTER_ROW_H + 12, 136, 32); }
int SettingsPrinterFormY(int y, int n) { return y + (n < 1 ? 1 : n > NOVA_WM_SETTINGS_PRINTER_ROWS ? NOVA_WM_SETTINGS_PRINTER_ROWS + 1 : n) * SETTINGS_PRINTER_ROW_H + 8; }
GdiRect SettingsPrinterAddress(int x, int ay, int w) { return SETTINGS_RECT(x, ay + 70, w - 112, 32); }
GdiRect SettingsPrinterAdd(int x, int ay, int w) { return SETTINGS_RECT(x + w - 100, ay + 70, 100, 32); }


int SettingsPrinterBodyHeight(const NovaWmSettingsPrinterInfo *p)
{
    return SettingsPrinterFormY(0, (int)p->count) + (p->error[0] ? 112 + GDI_FONT_H : 102);
}

int SettingsPaintPrinters(const NovaWmSettingsPrinterInfo *p, int x, int y, int w)
{
    int n = (int)p->count;
    for (int i = 0; i < n && i < NOVA_WM_SETTINGS_PRINTER_ROWS; ++i) {
        const NovaWmSettingsPrinterRow *row = &p->rows[i];
        int ry = y + i * SETTINGS_PRINTER_ROW_H;
        GdiRoundRect(SETTINGS_RECT(x, ry, w, SETTINGS_PRINTER_ROW_H - 8), 8, UI_CARD, GDI_TRANSPARENT);
        AppDrawGlyph(GL_PRINTER, x + 16, ry + 14, 24, UI_TEXT2);
        GdiTextBold(x + 52, ry + 8, row->name, UI_TEXT);
        GdiTextT(x + 52, ry + 30, row->status, UI_TEXT2);
        if (!row->primary) SETTINGS_PRINTER_BUTTON(SettingsPrinterDefault(x, y, w, i), "Set as default", false);
        SETTINGS_PRINTER_BUTTON(SettingsPrinterRemove(x, y, w, i), "Remove", false);
    }
    if (!n) GdiTextT(x, y + 8, "No printers.", UI_TEXT2);
    if (n > NOVA_WM_SETTINGS_PRINTER_ROWS)
        GdiTextT(x + 16, y + NOVA_WM_SETTINGS_PRINTER_ROWS * SETTINGS_PRINTER_ROW_H + 12, p->more, UI_TEXT2);
    int ay = SettingsPrinterFormY(y, n);
    GdiTextBold(x, ay, "Add a network printer", UI_TEXT);
    GdiTextT(x, ay + 24, "Its IP address or host name, or an ipp://, ipps:// or http:// address.", UI_TEXT2);
    GdiTextT(x, ay + 44, "Printers that support IPP Everywhere (Mopria) print without a driver.", UI_TEXT2);
    GdiRect b = SettingsPrinterAddress(x, ay, w);
    GdiRoundRect(b, 6, UI_BG, GDI_TRANSPARENT);
    GdiRoundBorderAlpha(b, 6, p->focused ? UI_ACCENT : GDI_WHITE, p->focused ? 200 : 30);
    bool editing = p->address[0] || p->focused;
    GdiTextT(b.x + 10, b.y + (b.h - GDI_FONT_H) / 2, editing ? p->address : "192.168.1.20",
             editing ? UI_TEXT : UI_TEXT2);
    if (p->focused) GdiFillRect(SETTINGS_RECT(b.x + 10 + GdiTextW(p->address) + 1, b.y + 7, 2, b.h - 14), UI_ACCENT);
    SETTINGS_PRINTER_BUTTON(SettingsPrinterAdd(x, ay, w), "Add", true);
    if (p->error[0]) GdiTextT(x, ay + 112, p->error, SETTINGS_PRINTER_ERROR);
    return y + SettingsPrinterBodyHeight(p);
}
