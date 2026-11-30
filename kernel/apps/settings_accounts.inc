/* Shared Accounts page and form layout. */
static void accounts_button(GdiRect r, const char *text, bool primary, bool paint, SettingsAccountHit hit,
                            void *context, enum SettingsAccountAction action, unsigned index)
{
    if (paint) UiPaintButton(r, text, primary);
    if (hit) hit(context, r, action, index);
}

static void accounts_initial(int x, int y, int size, uint32_t initial)
{
    char text[2] = {(char)initial, 0};
    GdiFillCircle(x + size / 2, y + size / 2, size / 2, UI_ACCENT_BG);
    if (size >= 48) GdiTextLarge(x + (size - GdiTextLargeW(text)) / 2,
                                 y + (size - GDI_LARGE_H) / 2, text, GDI_WHITE);
    else GdiTextCenter(x, y + (size - GDI_FONT_H) / 2, size, text, GDI_WHITE);
}

static int picture_columns(int width)
{
    int columns = (width + 12) / 100;
    return columns > 0 ? columns : 1;
}

static GdiRect picture_tile(unsigned index, int x, int y, int width)
{
    unsigned cols = (unsigned)picture_columns(width);
    return SETTINGS_RECT(x + (int)(index % cols) * 100, y + 52 + (int)(index / cols) * 100, 88, 88);
}

GdiRect SettingsAccountsImageRect(const NovaWmSettingsAccountsInfo *p, unsigned slot, int x, int y, int width)
{
    if (p->page == NOVA_WM_ACCOUNTS_PICTURES) return picture_tile(slot + 1, x, y, width);
    if (p->page != NOVA_WM_ACCOUNTS_OVERVIEW) return (GdiRect){0};
    if (!slot) return SETTINGS_RECT(x + 20, y + 20, 64, 64);
    return SETTINGS_RECT(x + 14, y + 118 + (p->note[0] ? 24 : 0) + 26 + 58 + (int)(slot - 1) * 60 + 9, 36, 36);
}

int SettingsAccountsBodyHeight(const NovaWmSettingsAccountsInfo *p, int width)
{
    if (p->page == NOVA_WM_ACCOUNTS_PICTURES)
        return 52 + ((int)p->count / picture_columns(width) + 1) * 100 + 8 + 32;
    int error = p->note[0] ? 12 + GDI_FONT_H : 0;
    if (p->page == NOVA_WM_ACCOUNTS_TYPE) return 32 + 32 + 48 + 32 + error;
    if (p->page == NOVA_WM_ACCOUNTS_REMOVE) return 92 + 32 + error;
    if (p->page != NOVA_WM_ACCOUNTS_OVERVIEW)
        return 40 + 3 * 50 + 8 + (p->page == NOVA_WM_ACCOUNTS_ADD ? 26 + 32 + 16 : 0) + 30 + 32 + error;
    return 118 + (p->note[0] ? 24 : 0) + 26 + 58 +
           (p->count ? (int)p->count * 60 : 4 + GDI_FONT_H);
}

static void accounts_choices(const NovaWmSettingsAccountsInfo *p, int x, int y, bool paint,
                             SettingsAccountHit hit, void *context)
{
    for (unsigned i = 0; i < 2; i++) {
        GdiRect b = SETTINGS_RECT(x + (int)i * 176, y, 168, 32);
        bool selected = p->admin == i;
        if (paint) {
            GdiRoundRect(b, 6, selected ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
            GdiTextCenter(b.x, b.y + 8, b.w, i ? "Administrator" : "Standard user",
                          selected ? GDI_WHITE : UI_TEXT);
        }
        if (hit) hit(context, b, SETTINGS_ACCOUNT_CHIP, i);
    }
}

static void accounts_submit_buttons(const NovaWmSettingsAccountsInfo *p, int x, int y, const char *accept,
                                    bool paint, SettingsAccountHit hit, void *context)
{
    int width = GdiTextW(accept) + 40;
    GdiRect ok = SETTINGS_RECT(x, y, width > 100 ? width : 100, 32);
    accounts_button(ok, accept, true, paint, hit, context, SETTINGS_ACCOUNT_OK, 0);
    accounts_button(SETTINGS_RECT(x + ok.w + 12, ok.y, 100, 32), "Cancel", false, paint, hit, context,
                    SETTINGS_ACCOUNT_CANCEL, 0);
    if (paint && p->note[0]) GdiTextT(x, ok.y + 44, p->note, GDI_C(0xE0, 0x60, 0x60));
}

static void accounts_form(const NovaWmSettingsAccountsInfo *p, int x, int y, int w,
                          bool paint, SettingsAccountHit hit, void *context)
{
    static const char *const labels[2][3] = {
        {"Current password", "New password", "Confirm new password"},
        {"User name", "Password", "Confirm password"}
    };
    if (p->page == NOVA_WM_ACCOUNTS_TYPE || p->page == NOVA_WM_ACCOUNTS_REMOVE) {
        bool type = p->page == NOVA_WM_ACCOUNTS_TYPE;
        if (paint) GdiTextBold(x, y, p->current.name, UI_TEXT);
        if (type) {
            accounts_choices(p, x, y + 32, paint, hit, context);
            if (paint) GdiTextT(x, y + 80,
                "An administrator can change settings, install programs and manage other accounts.", UI_TEXT2);
        } else if (paint) {
            GdiTextT(x, y + 32, p->explanation, UI_TEXT2);
            GdiTextT(x, y + 56, "Back up anything you want to keep before you delete it.", UI_TEXT2);
        }
        accounts_submit_buttons(p, x, y + (type ? 112 : 92), type ? "OK" : "Delete account and data",
                                paint, hit, context);
        return;
    }
    bool add = p->page == NOVA_WM_ACCOUNTS_ADD;
    if (paint) GdiTextBold(x, y, add ? "Create a user for this PC" : "Change your password", UI_TEXT);
    for (unsigned i = 0; i < 3; i++) {
        if (!(p->fields & (1u << i))) continue;
        int row = y + 40 + (int)i * 50;
        GdiRect b = SETTINGS_RECT(x + w - 276, row + 6, 260, 32);
        if (paint) {
            bool focused = p->focus == i;
            GdiRoundRect(SETTINGS_RECT(x, row, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
            GdiTextT(x + 16, row + 14, labels[add][i], UI_TEXT);
            GdiRoundRect(b, 6, UI_BG, GDI_TRANSPARENT);
            GdiRoundBorderAlpha(b, 6, focused ? UI_ACCENT : GDI_WHITE, focused ? 200 : 30);
            int tx = b.x + 10;
            if (add && !i) {
                GdiTextT(tx, b.y + (b.h - GDI_FONT_H) / 2, p->user_name, UI_TEXT);
                tx += GdiTextW(p->user_name);
            } else {
                for (unsigned dot = 0; dot < p->dots[i]; dot++)
                    GdiFillCircle(b.x + 14 + (int)dot * 8, b.y + b.h / 2, 3, UI_TEXT);
                tx += (int)p->dots[i] * 8;
            }
            if (focused) GdiFillRect(SETTINGS_RECT(tx + 1, b.y + 7, 2, b.h - 14), UI_ACCENT);
        }
        if (hit) hit(context, b, SETTINGS_ACCOUNT_FIELD, i);
    }
    int end = y + 40 + 3 * 50 + 8;
    if (add) {
        if (paint) GdiTextBold(x, end, "Account type", UI_TEXT);
        accounts_choices(p, x, end + 26, paint, hit, context);
        end += 26 + 32 + 16;
    }
    if (paint) GdiTextT(x, end, add ? "Leave the password blank to sign in without one." :
                                    "Leave the new password blank to sign in without one.", UI_TEXT2);
    accounts_submit_buttons(p, x, end + 30, add ? "Create" : "Save", paint, hit, context);
}

static bool paint_account_image(GdiRect r, const UINT32 *const *pictures, unsigned slot, int width)
{
#ifdef SETTINGS_ACCOUNTS_DRAW_IMAGE
    (void)pictures;
    (void)width;
    return SETTINGS_ACCOUNTS_DRAW_IMAGE(r, slot);
#else
    if (!pictures || !pictures[slot]) return false;
    WallpaperPaintCover(r, pictures[slot], width, NOVA_WM_WALLPAPER_THUMB_HEIGHT);
    return true;
#endif
}

static void accounts_pictures(const NovaWmSettingsAccountsInfo *p, int x, int y, int w, int bottom,
                              bool paint, SettingsAccountHit hit, void *context, const UINT32 *const *pictures, int source_width)
{
    GdiRect none = picture_tile(0, x, y, w);
    if (paint) {
        GdiTextBold(x, y, "Choose your picture", UI_TEXT);
        GdiTextT(x, y + 22, "PNG pictures in C:\\Windows\\Web\\Wallpaper (add more in Personalization)", UI_TEXT2);
        GdiRoundRect(none, 8, UI_CARD, GDI_TRANSPARENT);
        GdiFillCircle(none.x + 44, none.y + 38, 26, UI_ACCENT_BG);
        char ini[2] = {(char)p->current.initial, 0};
        GdiTextCenter(none.x, none.y + 30, none.w, ini, GDI_WHITE);
        GdiTextCenter(none.x, none.y + 68, none.w, "None", UI_TEXT2);
        if (!p->picture_selection) GdiRoundBorderAlpha(none, 8, UI_ACCENT, 255);
    }
    if (hit) hit(context, none, SETTINGS_ACCOUNT_PICTURE_NONE, 0);
    for (unsigned i = 0; i < p->count; ++i) {
        GdiRect r = SettingsAccountsImageRect(p, i, x, y, w);
        if (paint) {
            if (!paint_account_image(r, pictures, i, source_width)) GdiRoundRect(r, 8, UI_HOVER, GDI_TRANSPARENT);
            if (p->picture_selection == i + 1) GdiRoundBorderAlpha(r, 8, UI_ACCENT, 255);
        }
        if (hit) hit(context, r, SETTINGS_ACCOUNT_PICTURE_CHOICE, i);
    }
    accounts_button(SETTINGS_RECT(x, bottom - 32, 100, 32), "Cancel", false, paint, hit, context,
                    SETTINGS_ACCOUNT_CANCEL, 0);
}

int SettingsAccountsBody(const NovaWmSettingsAccountsInfo *p, int x, int y, int w,
                         bool paint, SettingsAccountHit hit, void *context, const UINT32 *const *pictures, int source_width)
{
    int bottom = y + SettingsAccountsBodyHeight(p, w);
    if (p->page == NOVA_WM_ACCOUNTS_PICTURES) {
        accounts_pictures(p, x, y, w, bottom, paint, hit, context, pictures, source_width);
        return bottom;
    }
    if (p->page != NOVA_WM_ACCOUNTS_OVERVIEW) {
        accounts_form(p, x, y, w, paint, hit, context);
        return bottom;
    }
    if (paint) {
        GdiRoundRect(SETTINGS_RECT(x, y, w, 104), 8, UI_CARD, GDI_TRANSPARENT);
        if (!paint_account_image(SETTINGS_RECT(x + 20, y + 20, 64, 64), pictures, 0, source_width))
            accounts_initial(x + 20, y + 20, 64, p->current.initial);
        GdiTextLarge(x + 104, y + 20, p->current.name, UI_TEXT);
        GdiTextT(x + 104, y + 58, p->current.status, UI_TEXT2);
    }
    accounts_button(SETTINGS_RECT(x + w - 166, y + 16, 150, 32), p->password ? "Change password" : "Add a password",
                    false, paint, hit, context, SETTINGS_ACCOUNT_PASSWORD, 0);
    accounts_button(SETTINGS_RECT(x + w - 166, y + 56, 150, 32), "Change picture", false, paint, hit, context,
                    SETTINGS_ACCOUNT_PICTURE, 0);
    y += 118;
    if (p->note[0]) {
        if (paint) GdiTextT(x, y, p->note, UI_ACCENT);
        y += 24;
    }
    if (paint) {
        GdiTextBold(x, y, "Other users", UI_TEXT);
        GdiRoundRect(SETTINGS_RECT(x, y + 26, w, 52), 6, UI_CARD, GDI_TRANSPARENT);
        GdiTextT(x + 16, y + 43, "Add other user", UI_TEXT);
    }
    y += 26;
    if (p->admin)
        accounts_button(SETTINGS_RECT(x + w - 146, y + 10, 130, 32), "Add account", true, paint, hit, context,
                        SETTINGS_ACCOUNT_ADD, 0);
    else if (paint) {
        const char *label = "An administrator adds accounts";
        GdiTextT(x + w - 16 - GdiTextW(label), y + 17, label, UI_TEXT3);
    }
    y += 58;
    for (unsigned i = 0; i < p->count; i++, y += 60) {
        const NovaWmSettingsAccountRow *a = &p->others[i];
        if (paint) {
            GdiRoundRect(SETTINGS_RECT(x, y, w, 54), 6, UI_CARD, GDI_TRANSPARENT);
            if (!paint_account_image(SETTINGS_RECT(x + 14, y + 9, 36, 36), pictures, i + 1, source_width))
                accounts_initial(x + 14, y + 9, 36, a->initial);
            GdiTextT(x + 62, y + 8, a->name, UI_TEXT);
            GdiTextT(x + 62, y + 28, a->status, UI_TEXT2);
        }
        if (p->admin) {
            accounts_button(SETTINGS_RECT(x + w - 308, y + 11, 190, 32), "Change account type", false,
                            paint, hit, context, SETTINGS_ACCOUNT_TYPE, i + 1);
            accounts_button(SETTINGS_RECT(x + w - 106, y + 11, 90, 32), "Remove", false,
                            paint, hit, context, SETTINGS_ACCOUNT_REMOVE, i + 1);
        }
    }
    if (paint && !p->count) GdiTextT(x, y + 4, "No other accounts on this PC yet.", UI_TEXT2);
    return bottom;
}
