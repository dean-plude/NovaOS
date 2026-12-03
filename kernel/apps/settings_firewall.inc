/* Shared Firewall page geometry and painter. */
#define FW_PROFILE_H 48
#define FW_RULE_H 40
#define FW_NETWORK_H 92

/* A Windows 11 toggle switch, 40 x 20 */
static void firewall_toggle(int x, int y, bool on)
{
    if (on) GdiRoundRect(SETTINGS_RECT(x, y, 40, 20), 10, UI_ACCENT, GDI_TRANSPARENT);
    else {
        GdiRoundRect(SETTINGS_RECT(x, y, 40, 20), 10, UI_BG, GDI_TRANSPARENT);
        GdiRoundBorderAlpha(SETTINGS_RECT(x, y, 40, 20), 10, UI_TEXT2, 255);
    }
    GdiFillCircle(on ? x + 30 : x + 10, y + 10, on ? 6 : 5, on ? GDI_C(0, 0, 0) : UI_TEXT2);
}

/* The page's parts (the painter and the mouse use the same numbers) */
GdiRect SettingsFirewallCategory(int px, int py, int pw, int i)        /* 0 Public, 1 Private */
{
    return SETTINGS_RECT(px + pw - 16 - (2 - i) * 104, py + 46, 96, 30);
}
static int firewall_profile_y(int py, int i) { return py + FW_NETWORK_H + 32 + i * (FW_PROFILE_H + 6); }
GdiRect SettingsFirewallProfileToggle(int px, int py, int pw, int i) { return SETTINGS_RECT(px + pw - 16 - 40, firewall_profile_y(py, i) + 14, 40, 20); }
static int firewall_rules_y(int py) { return firewall_profile_y(py, 3) + 34; }
GdiRect SettingsFirewallRuleToggle(int px, int py, int pw, int i) { return SETTINGS_RECT(px + pw - 16 - 40, firewall_rules_y(py) + i * (FW_RULE_H + 4) + 10, 40, 20); }
GdiRect SettingsFirewallRestore(int px, int py, int pw) { return SETTINGS_RECT(px + pw - 150, firewall_rules_y(py) - 34, 150, 28); }

static const char *const firewall_profile_names[3] = { "Domain network", "Private network", "Public network" };


int SettingsFirewallBodyHeight(const NovaWmSettingsFirewallInfo *p)
{
    return firewall_rules_y(0) + (int)p->count * (FW_RULE_H + 4) + 4 +
           (p->footer[0] ? 22 : 0) + (p->note[0] ? 22 : 0);
}

int SettingsPaintFirewall(const NovaWmSettingsFirewallInfo *p, int x, int y, int w)
{
    static const char *const network_state[] = { "Public network", "Private network", "Domain network" };
    GdiRoundRect(SETTINGS_RECT(x, y, w, FW_NETWORK_H), 8, UI_CARD, GDI_TRANSPARENT);
    AppDrawGlyph(GL_NETWORK, x + 16, y + 16, 20, UI_TEXT);
    GdiTextBold(x + 48, y + 16, p->connected ? p->network : "Not connected", UI_TEXT);
    GdiTextT(x + 48, y + 40, p->connected ? network_state[p->category] :
             "Public network rules apply until the PC joins a network", UI_TEXT2);
    if (p->connected && p->category != 2) {
        GdiTextT(x + 16, y + 66, "Network profile type", UI_TEXT3);
        for (int i = 0; i < 2; ++i) {
            GdiRect r = SettingsFirewallCategory(x, y, w, i);
            bool on = p->category == (uint32_t)i;
            const char *text = i ? "Private" : "Public";
            GdiRoundRect(r, 6, on ? UI_ACCENT_BG : UI_HOVER, GDI_TRANSPARENT);
            GdiTextT(r.x + (r.w - GdiTextW(text)) / 2, r.y + (r.h - GDI_FONT_H) / 2, text, on ? UI_TEXT : UI_TEXT2);
        }
    }

    GdiTextBold(x, y + FW_NETWORK_H + 8, "Firewall", UI_TEXT);
    for (int i = 0; i < 3; ++i) {
        int ry = firewall_profile_y(y, i);
        uint32_t flags = p->profile[i];
        bool enabled = flags & NOVA_WM_FIREWALL_ENABLED;
        GdiRoundRect(SETTINGS_RECT(x, ry, w, FW_PROFILE_H), 8, UI_CARD, GDI_TRANSPARENT);
        GdiTextT(x + 16, ry + 6, firewall_profile_names[i], UI_TEXT);
        if (p->active_profiles & (1u << i))
            GdiTextT(x + 16 + GdiTextW(firewall_profile_names[i]), ry + 6, "  (active)", UI_TEXT);
        const char *state = !enabled ? "Off: this PC is not protected on these networks" :
                            flags & NOVA_WM_FIREWALL_BLOCK_ALL ? "On, blocking all incoming connections" :
                            flags & NOVA_WM_FIREWALL_DEFAULT_IN ? "On, incoming connections allowed" :
                            "On, incoming connections blocked unless a rule allows them";
        GdiTextT(x + 16, ry + 26, state, enabled ? UI_TEXT2 : GDI_C(0xE8, 0xA8, 0x20));
        GdiRect t = SettingsFirewallProfileToggle(x, y, w, i);
        firewall_toggle(t.x, t.y, enabled);
    }

    int ry = firewall_rules_y(y);
    GdiTextBold(x, ry - 28, p->header, UI_TEXT);
    UiPaintButton(SettingsFirewallRestore(x, y, w), "Restore defaults", false);
    for (unsigned i = 0; i < p->count; ++i) {
        const NovaWmSettingsFirewallRule *row = &p->rules[i];
        int yy = ry + (int)i * (FW_RULE_H + 4);
        GdiRoundRect(SETTINGS_RECT(x, yy, w, FW_RULE_H), 6, UI_CARD, GDI_TRANSPARENT);
        GdiTextT(x + 16, yy + 2, row->name, row->enabled ? UI_TEXT : UI_TEXT3);
        GdiTextT(x + 16, yy + 20, row->detail, UI_TEXT3);
        GdiRect t = SettingsFirewallRuleToggle(x, y, w, (int)i);
        firewall_toggle(t.x, t.y, row->enabled != 0);
    }
    int ny = ry + (int)p->count * (FW_RULE_H + 4) + 4;
    if (p->footer[0]) { GdiTextT(x + 16, ny, p->footer, UI_TEXT2); ny += 22; }
    if (p->note[0]) GdiTextT(x, ny, p->note, GDI_C(0xE0, 0x60, 0x60));
    return y + SettingsFirewallBodyHeight(p);
}
