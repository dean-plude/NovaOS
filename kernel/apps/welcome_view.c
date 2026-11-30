#include "welcome_view.h"
#include "icon_view.h"
#include "palette.h"
#include "ui_button.h"

#define BUTTON_W 132
#define BUTTON_H 32

GdiRect WelcomeNextRect(GdiRect c)
{
    return RECT(c.w - WELCOME_PAD - BUTTON_W, c.h - WELCOME_PAD - BUTTON_H, BUTTON_W, BUTTON_H);
}

GdiRect WelcomeBackRect(GdiRect c)
{
    return RECT(c.w - WELCOME_PAD - 2 * BUTTON_W - 12, c.h - WELCOME_PAD - BUTTON_H, BUTTON_W, BUTTON_H);
}

bool WelcomeSnapshotEligible(unsigned page, bool first, bool tz_only, bool kbd_only)
{
    return !first && page <= NOVA_WM_WELCOME_FINISH &&
           (!tz_only || page == NOVA_WM_WELCOME_TIMEZONE) &&
           (!kbd_only || page == NOVA_WM_WELCOME_KEYBOARD);
}

bool WelcomeNameValid(const char *name, unsigned length, char *trimmed)
{
    if (!name || length > NOVA_WM_WELCOME_NAME_MAX) return false;
    unsigned first = 0, end = length;
    while (first < end && name[first] == ' ') first++;
    while (end > first && name[end - 1] == ' ') end--;
    if (first == end || name[end - 1] == '.') return false;
    if (trimmed) {
        __builtin_memcpy(trimmed, name + first, end - first);
        trimmed[end - first] = 0;
    }
    return true;
}

void WelcomePaintButton(GdiRect rect, const char *label, bool primary, bool enabled)
{
    if (enabled) { UiPaintButton(rect, label, primary); return; }
    GdiRoundRect(rect, 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextCenter(rect.x, rect.y + (rect.h - GDI_FONT_H) / 2, rect.w, label, UI_TEXT3);
}

void WelcomeWrapText(int x, int y, int width, const char *text, GdiColor color)
{
    char line[160];
    const char *p = text;
    while (*p) {
        int n = 0, last_space = -1;
        while (p[n] && p[n] != '\n' && n < (int)sizeof(line) - 1) {
            line[n] = p[n];
            line[n + 1] = 0;
            if (p[n] == ' ') last_space = n;
            if (GdiTextW(line) > width && last_space > 0) { n = last_space; break; }
            n++;
        }
        line[n] = 0;
        GdiTextT(x, y, line, color);
        y += 22;
        p += n;
        if (*p == '\n') y += 10;
        while (*p == ' ' || *p == '\n') p++;
    }
}

void WelcomePaintSidebar(GdiRect c, unsigned page, bool shortcut, WelcomeDrawIcon draw_icon, void *context)
{
    static const char *const steps[] = { "Welcome", "Your name", "Time zone", "Keyboard", "Display", "Finish" };
    GdiFillRect(RECT(c.x, c.y, WELCOME_SIDE_W, c.h), UI_PANEL);
    draw_icon(context, c.x + 24, c.y + 28, NOVA_WM_WELCOME_ICON_SIDE);
    GdiTextBold(c.x + 24, c.y + 92, "Set up NovaOS", UI_TEXT);
    if (shortcut) {
        GdiTextT(c.x + 46, c.y + 140, steps[page], UI_TEXT);
        GdiFillCircle(c.x + 30, c.y + 148, 5, UI_ACCENT);
        return;
    }
    for (unsigned i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        int y = c.y + 140 + (int)i * 30;
        bool done = i < page, now = i == page;
        GdiFillCircle(c.x + 30, y + 8, 5, now ? UI_ACCENT : done ? UI_TEXT2 : UI_LINE);
        GdiTextT(c.x + 46, y, steps[i], now ? UI_TEXT : done ? UI_TEXT2 : UI_TEXT3);
    }
}

static GdiRect at_client(GdiRect rect, GdiRect client)
{
    rect.x += client.x;
    rect.y += client.y;
    return rect;
}

void WelcomePaintEarly(GdiRect c, unsigned page, bool first, const char *name, unsigned name_bytes,
                       WelcomeDrawIcon draw_icon, void *context)
{
    WelcomePaintSidebar(c, page, false, draw_icon, context);
    int x = c.x + WELCOME_SIDE_W + WELCOME_PAD, y = c.y + WELCOME_PAD;
    int tw = WELCOME_WIDTH - WELCOME_SIDE_W - 2 * WELCOME_PAD;
    GdiRect next = at_client(WelcomeNextRect(c), c), back = at_client(WelcomeBackRect(c), c);
    if (page == NOVA_WM_WELCOME_INTRO) {
        GdiTextLarge(x, y, "Welcome to NovaOS", UI_TEXT);
        WelcomeWrapText(x, y + 48, tw, first
             ? "NovaOS is installed on this PC. Before you start, choose the name you go by on it, "
               "your time zone, your keyboard layout and the resolution of your display.\nSettings "
               "changes the time zone, keyboard and resolution later on, and `start welcome` in the "
               "Terminal brings these screens back."
             : "These are the screens NovaOS shows the first time it starts after it is installed: "
               "the name you go by on this PC, your time zone, your keyboard layout and the "
               "resolution of your display.", UI_TEXT2);
        WelcomePaintButton(next, "Next", true, true);
        if (!first) WelcomePaintButton(back, "Cancel", false, true);
        return;
    }

    GdiTextLarge(x, y, "Who's going to use this PC?", UI_TEXT);
    GdiTextT(x, y + 40, "Your name is shown on the Start menu and given to programs.", UI_TEXT2);
    GdiRect f = RECT(x, y + 110, tw, 40);
    GdiRoundRect(f, 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundBorderAlpha(f, 6, UI_ACCENT, 200);
    GdiTextT(f.x + 12, f.y + (f.h - GDI_FONT_H) / 2, name, UI_TEXT);
    int cx = f.x + 12 + GdiTextW(name) + 1;
    GdiFillRect(RECT(cx, f.y + 10, 2, f.h - 20), UI_ACCENT);
    GdiTextT(x, f.y + f.h + 12, "Up to 20 characters, without \" / \\ [ ] : ; | = , + * ? < > @", UI_TEXT3);
    WelcomePaintButton(next, "Next", true, WelcomeNameValid(name, name_bytes, NULL));
    WelcomePaintButton(back, "Back", false, true);
}

#define WELCOME_TZ_FIND_H 32
#define WELCOME_TZ_FIND_Y (WELCOME_PAD + 72)

GdiRect WelcomeTimezoneList(GdiRect c)
{
    int y = WELCOME_TZ_FIND_Y + WELCOME_TZ_FIND_H + 8;
    int h = WelcomeNextRect(c).y - 12 - y;
    return RECT(WELCOME_SIDE_W + WELCOME_PAD, y, WELCOME_WIDTH - WELCOME_SIDE_W - 2 * WELCOME_PAD,
                h - h % WELCOME_LIST_ROW_H);
}

void WelcomePaintTimezone(GdiRect c, bool shortcut, const char *headline, const char *find,
                          unsigned rows, unsigned selected, WelcomeRowName row_name, const void *context)
{
    int x = c.x + WELCOME_SIDE_W + WELCOME_PAD, y = c.y + WELCOME_PAD;
    GdiTextLarge(x, y, "Choose your time zone", UI_TEXT);
    GdiTextT(x, y + 40, headline, UI_TEXT2);
    GdiRect f = RECT(x, c.y + WELCOME_TZ_FIND_Y, WELCOME_WIDTH - WELCOME_SIDE_W - 2 * WELCOME_PAD,
                    WELCOME_TZ_FIND_H);
    GdiRoundRect(f, 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundBorderAlpha(f, 6, UI_ACCENT, *find ? 200 : 80);
    if (*find) {
        GdiTextT(f.x + 12, f.y + (f.h - GDI_FONT_H) / 2, find, UI_TEXT);
        GdiFillRect(RECT(f.x + 12 + GdiTextW(find) + 1, f.y + 8, 2, f.h - 16), UI_ACCENT);
    } else {
        GdiTextT(f.x + 12, f.y + (f.h - GDI_FONT_H) / 2, "Find a city", UI_TEXT3);
    }
    GdiRect list = at_client(WelcomeTimezoneList(c), c);
    GdiRoundRect(list, 6, UI_CARD, GDI_TRANSPARENT);
    for (unsigned i = 0; i < rows; ++i) {
        GdiRect row = RECT(list.x, list.y + (int)i * WELCOME_LIST_ROW_H, list.w, WELCOME_LIST_ROW_H);
        bool on = i + 1 == selected;
        if (on) GdiRoundRect(row, 6, UI_ACCENT, GDI_TRANSPARENT);
        GdiTextT(row.x + 10, row.y + (WELCOME_LIST_ROW_H - GDI_FONT_H) / 2, row_name(context, i),
                 on ? GDI_WHITE : UI_TEXT);
    }
    WelcomePaintButton(at_client(WelcomeNextRect(c), c), shortcut ? "Save" : "Next", true, true);
    WelcomePaintButton(at_client(WelcomeBackRect(c), c), shortcut ? "Cancel" : "Back", false, true);
}

static GdiRect keyboard_test_rect(GdiRect c)
{
    return RECT(WELCOME_SIDE_W + WELCOME_PAD, WelcomeNextRect(c).y - 16 - 40,
                WELCOME_WIDTH - WELCOME_SIDE_W - 2 * WELCOME_PAD, 40);
}

GdiRect WelcomeKeyboardList(GdiRect c)
{
    int y = WELCOME_PAD + 72, h = keyboard_test_rect(c).y - 12 - y;
    return RECT(WELCOME_SIDE_W + WELCOME_PAD, y, WELCOME_WIDTH - WELCOME_SIDE_W - 2 * WELCOME_PAD,
                h - h % WELCOME_LIST_ROW_H);
}

static int test_glyph_width(NovaWmWelcomeGlyph glyph)
{
    char one[2] = { (char)glyph.base, 0 };
    return glyph.base ? GdiTextW(one) : 9;
}

/* The desktop font has ASCII glyphs. Overlay the accent resolved by the kernel. */
static void accent(int x, int y, int w, UINT16 acc, GdiColor col)
{
    int m = x + w / 2, t = y + 1;                       /* (over a lower-case letter's top) */
    switch (acc) {
    case 0xB4:  GdiLine(GDI_PT(m - 1, t + 3), GDI_PT(m + 2, t), 20, col); break;                 /* acute */
    case 0x60:  GdiLine(GDI_PT(m - 2, t), GDI_PT(m + 1, t + 3), 20, col); break;                 /* grave */
    case 0x5E:  GdiLine(GDI_PT(m - 3, t + 3), GDI_PT(m, t), 20, col);                            /* circumflex */
                GdiLine(GDI_PT(m, t), GDI_PT(m + 3, t + 3), 20, col); break;
    case 0x2C7: GdiLine(GDI_PT(m - 3, t), GDI_PT(m, t + 3), 20, col);                            /* caron */
                GdiLine(GDI_PT(m, t + 3), GDI_PT(m + 3, t), 20, col); break;
    case 0xA8:  GdiFillRect(RECT(m - 3, t + 1, 2, 2), col); GdiFillRect(RECT(m + 1, t + 1, 2, 2), col); break;
    case 0x7E:  GdiLine(GDI_PT(m - 3, t + 3), GDI_PT(m - 1, t + 1), 18, col);                    /* tilde */
                GdiLine(GDI_PT(m - 1, t + 1), GDI_PT(m + 1, t + 3), 18, col);
                GdiLine(GDI_PT(m + 1, t + 3), GDI_PT(m + 3, t + 1), 18, col); break;
    case 0xB8: case 0x2DB:                                                              /* cedilla, ogonek */
                GdiLine(GDI_PT(m, y + GDI_FONT_H - 3), GDI_PT(m + 1, y + GDI_FONT_H), 20, col); break;
    case 0x2DA: GdiFillCircle(m, t + 1, 2, col); break;                                 /* ring */
    default:    GdiFillRect(RECT(m - 1, t + 1, 2, 2), col); break;                     /* dot, macron... */
    }
}

static int paint_test_text(int x, int y, const NovaWmWelcomeGlyph *test, unsigned n, int w)
{
    unsigned first = 0;
    int width = 0;
    for (unsigned i = 0; i < n; i++) width += test_glyph_width(test[i]);
    while (first < n && width > w) width -= test_glyph_width(test[first++]);
    for (unsigned i = first; i < n; i++) {
        const NovaWmWelcomeGlyph glyph = test[i];
        int cw = test_glyph_width(glyph);
        if (glyph.base) {
            char one[2] = { (char)glyph.base, 0 };
            GdiTextT(x, y, one, UI_TEXT);
            if (glyph.accent)
                accent(x, glyph.base >= 'A' && glyph.base <= 'Z' ? y - 4 : y, cw, glyph.accent, UI_TEXT);
        } else {
            GdiRoundBorderAlpha(RECT(x + 1, y + 2, cw - 2, GDI_FONT_H - 4), 1, UI_TEXT, 160);
        }
        x += cw;
    }
    return x;
}

void WelcomePaintKeyboard(GdiRect c, bool shortcut, unsigned rows, unsigned selected,
                          WelcomeRowName row_name, const void *context,
                          const NovaWmWelcomeGlyph *test, unsigned test_count)
{
    int x = c.x + WELCOME_SIDE_W + WELCOME_PAD, y = c.y + WELCOME_PAD;
    GdiTextLarge(x, y, "Choose your keyboard layout", UI_TEXT);
    GdiTextT(x, y + 40, "Pick the layout of the keys on your keyboard, then try it in the box below.", UI_TEXT2);
    GdiRect list = at_client(WelcomeKeyboardList(c), c);
    GdiRoundRect(list, 6, UI_CARD, GDI_TRANSPARENT);
    for (unsigned i = 0; i < rows; i++) {
        GdiRect row = RECT(list.x, list.y + (int)i * WELCOME_LIST_ROW_H, list.w, WELCOME_LIST_ROW_H);
        bool on = i + 1 == selected;
        if (on) GdiRoundRect(row, 6, UI_ACCENT, GDI_TRANSPARENT);
        GdiTextT(row.x + 10, row.y + (WELCOME_LIST_ROW_H - GDI_FONT_H) / 2, row_name(context, i),
                 on ? GDI_WHITE : UI_TEXT);
    }
    GdiRect f = at_client(keyboard_test_rect(c), c);
    GdiRoundRect(f, 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundBorderAlpha(f, 6, UI_ACCENT, test_count ? 200 : 80);
    int ty = f.y + (f.h - GDI_FONT_H) / 2;
    if (test_count) {
        int cx = paint_test_text(f.x + 12, ty, test, test_count, f.w - 24);
        GdiFillRect(RECT(cx + 1, f.y + 8, 2, f.h - 16), UI_ACCENT);
    } else {
        GdiTextT(f.x + 12, ty, "Type here to try the layout", UI_TEXT3);
    }
    WelcomePaintButton(at_client(WelcomeNextRect(c), c), shortcut ? "Save" : "Next", true, true);
    WelcomePaintButton(at_client(WelcomeBackRect(c), c), shortcut ? "Close" : "Back", false, true);
}

#define CHIP_W 108
#define CHIP_H 36
#define CHIP_GAP 8

int WelcomeModeColumns(void)
{
    return (WELCOME_WIDTH - WELCOME_SIDE_W - 2 * WELCOME_PAD + CHIP_GAP) / (CHIP_W + CHIP_GAP);
}

GdiRect WelcomeModeChip(int index)
{
    int cols = WelcomeModeColumns();
    return RECT(WELCOME_SIDE_W + WELCOME_PAD + (index % cols) * (CHIP_W + CHIP_GAP),
                WELCOME_PAD + 96 + (index / cols) * (CHIP_H + CHIP_GAP), CHIP_W, CHIP_H);
}

void WelcomePaintDisplay(GdiRect c, const NovaWmWelcomeDisplay *display)
{
    int x = c.x + WELCOME_SIDE_W + WELCOME_PAD, y = c.y + WELCOME_PAD;
    int tw = WELCOME_WIDTH - WELCOME_SIDE_W - 2 * WELCOME_PAD;
    GdiTextLarge(x, y, "Choose a resolution", UI_TEXT);
    WelcomeWrapText(x, y + 40, tw, display->headline, UI_TEXT2);
    if (!display->count) WelcomeWrapText(x, y + 96, tw, "This display offers no other modes.", UI_TEXT3);
    for (unsigned i = 0; i < display->count; i++) {
        if (!display->modes[i][0]) continue;
        GdiRect r = at_client(WelcomeModeChip((int)i), c);
        bool on = i + 1 == display->selected;
        GdiRoundRect(r, 6, on ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
        GdiTextCenter(r.x, r.y + (r.h - GDI_FONT_H) / 2, r.w, display->modes[i],
                      on ? GDI_WHITE : UI_TEXT);
    }
    WelcomePaintButton(at_client(WelcomeNextRect(c), c), "Next", true, true);
    WelcomePaintButton(at_client(WelcomeBackRect(c), c), "Back", false, true);
}

void WelcomePaintFinish(GdiRect c, const NovaWmWelcomeFinish *finish)
{
    int x = c.x + WELCOME_SIDE_W + WELCOME_PAD, y = c.y + WELCOME_PAD;
    int tw = WELCOME_WIDTH - WELCOME_SIDE_W - 2 * WELCOME_PAD;
    GdiTextLarge(x, y, finish->headline, UI_TEXT);
    WelcomeWrapText(x, y + 48, tw, "Your desktop is ready. Programs are in the Start menu and the App Store, and "
                    "Settings changes the time zone, keyboard, resolution, sound, network and more.", UI_TEXT2);
    WelcomePaintButton(at_client(WelcomeNextRect(c), c), "Start", true, true);
    WelcomePaintButton(at_client(WelcomeBackRect(c), c), "Back", false, true);
}

static bool valid_client(GdiRect c)
{
    return c.w > 0 && c.h > 0 && c.w <= 32768 && c.h <= 32768 &&
           c.x >= -32768 && c.x <= 32768 && c.y >= -32768 && c.y <= 32768;
}

static bool valid_name(const char *name, unsigned length)
{
    if (!name || length > NOVA_WM_WELCOME_NAME_MAX || name[length]) return false;
    for (unsigned i = 0; i < length; i++)
        if (!name[i]) return false;
    return true;
}

static size_t icon_tail(unsigned scale)
{
    size_t side = NOVA_WM_WELCOME_ICON_SIDE * scale;
    return side * side * sizeof(uint32_t);
}

static size_t page_tail(unsigned page)
{
    switch (page) {
    case NOVA_WM_WELCOME_TIMEZONE: return sizeof(NovaWmWelcomeTimezone);
    case NOVA_WM_WELCOME_KEYBOARD: return sizeof(NovaWmWelcomeKeyboard);
    case NOVA_WM_WELCOME_DISPLAY: return sizeof(NovaWmWelcomeDisplay);
    case NOVA_WM_WELCOME_FINISH: return sizeof(NovaWmWelcomeFinish);
    default: return 0;
    }
}

static bool shortcut_page(unsigned page)
{
    return page == NOVA_WM_WELCOME_TIMEZONE || page == NOVA_WM_WELCOME_KEYBOARD;
}

static bool make_snapshot(GdiRect c, unsigned page, const char *name, unsigned name_bytes,
                          bool shortcut, const void *page_data, uint64_t generation, unsigned scale,
                          WelcomeExportIcon export_icon, void *dst, size_t capacity, size_t *written)
{
    size_t extra = page_tail(page);
    if (!generation || !valid_client(c) || page > NOVA_WM_WELCOME_FINISH ||
        (extra != 0) != (page_data != NULL) || (shortcut && !shortcut_page(page)) ||
        (scale != 1 && scale != 2) || !export_icon || !dst || !written ||
        (uintptr_t)dst % _Alignof(uint32_t) || capacity < sizeof(NovaWmWelcomePaint) + icon_tail(scale) + extra)
        return false;
    if (page != NOVA_WM_WELCOME_NAME) { name = ""; name_bytes = 0; }
    if (!valid_name(name, name_bytes)) return false;
    NovaWmWelcomePaint paint = {
        .generation = generation, .width = (uint32_t)c.w, .height = (uint32_t)c.h,
        .scale = scale, .page = page, .name_bytes = name_bytes, .shortcut = shortcut,
    };
    __builtin_memcpy(paint.name, name, name_bytes);
    uint32_t *pixels = (uint32_t *)((char *)dst + sizeof(paint));
    export_icon(scale, &paint.icon, pixels);
    __builtin_memcpy(dst, &paint, sizeof(paint));
    *written = WelcomePaintPacketBytes(&paint);
    if (extra) __builtin_memcpy((char *)dst + *written - extra, page_data, extra);
    return true;
}

bool WelcomeMakePaintSnapshot(GdiRect c, unsigned page, const char *name, unsigned name_bytes,
                              uint64_t generation, unsigned scale, WelcomeExportIcon export_icon,
                              void *dst, size_t capacity, size_t *written)
{
    return make_snapshot(c, page, name, name_bytes, false, NULL, generation, scale,
                         export_icon, dst, capacity, written);
}

bool WelcomeMakeTimezoneSnapshot(GdiRect c, bool shortcut, const NovaWmWelcomeTimezone *timezone,
                                 uint64_t generation, unsigned scale, WelcomeExportIcon export_icon,
                                 void *dst, size_t capacity, size_t *written)
{
    return make_snapshot(c, NOVA_WM_WELCOME_TIMEZONE, "", 0, shortcut, timezone, generation, scale,
                         export_icon, dst, capacity, written);
}

bool WelcomeMakePageSnapshot(GdiRect c, unsigned page, bool shortcut, const void *page_data,
                             uint64_t generation, unsigned scale, WelcomeExportIcon export_icon,
                             void *dst, size_t capacity, size_t *written)
{
    if (!page_data) return false;
    return make_snapshot(c, page, "", 0, shortcut, page_data, generation, scale,
                         export_icon, dst, capacity, written);
}

size_t WelcomePaintPacketBytes(const NovaWmWelcomePaint *paint)
{
    if (paint->page > NOVA_WM_WELCOME_FINISH || (paint->scale != 1 && paint->scale != 2)) return 0;
    size_t tail = paint->icon.kind == NOVA_WM_ICON_ARGB ? icon_tail(paint->scale) : 0;
    return sizeof(*paint) + tail + page_tail(paint->page);
}

typedef struct { const NovaWmIconPaint *icon; const uint32_t *pixels; } WelcomeSnapshotIcon;

static void paint_snapshot_icon(void *context, int x, int y, int size)
{
    const WelcomeSnapshotIcon *asset = context;
    AppPaintIcon(asset->icon, asset->pixels, x, y, size);
}

static const char *timezone_row(const void *context, unsigned index)
{
    const NovaWmWelcomeTimezone *timezone = context;
    return timezone->rows[index];
}

static const char *keyboard_row(const void *context, unsigned index)
{
    const NovaWmWelcomeKeyboard *keyboard = context;
    return keyboard->rows[index];
}

bool WelcomePaintSnapshot(const void *packet, size_t bytes, uint64_t generation, GdiRect c)
{
    NovaWmWelcomePaint p;
    if (!packet || bytes < sizeof(p) || !generation || !valid_client(c) ||
        (uintptr_t)packet % _Alignof(uint32_t))
        return false;
    __builtin_memcpy(&p, packet, sizeof(p));
    if (p.generation != generation || p.width != (uint32_t)c.w || p.height != (uint32_t)c.h ||
        (p.scale != 1 && p.scale != 2) || p.scale != (uint32_t)GdiScale() ||
        p.page > NOVA_WM_WELCOME_FINISH || (p.page != NOVA_WM_WELCOME_NAME && p.name_bytes) ||
        p.shortcut > 1 || (p.shortcut && !shortcut_page(p.page)) ||
        p.reserved_tail[0] || p.reserved_tail[1] || p.reserved_tail[2] ||
        !valid_name(p.name, p.name_bytes))
        return false;
    if (bytes != WelcomePaintPacketBytes(&p) ||
        (p.icon.kind != NOVA_WM_ICON_ARGB &&
         (p.icon.kind != NOVA_WM_ICON_APP || p.icon.app_id != APP_WELCOME ||
          p.icon.label[sizeof(p.icon.label) - 1])))
        return false;
    WelcomeSnapshotIcon asset = { &p.icon, (const uint32_t *)((const char *)packet + sizeof(p)) };
    const void *data = (const char *)packet + bytes - page_tail(p.page);
    switch (p.page) {
    case NOVA_WM_WELCOME_TIMEZONE: {
        const NovaWmWelcomeTimezone *tz = data;
        int rows = WelcomeTimezoneList(c).h / WELCOME_LIST_ROW_H;
        if (rows < 0 || tz->count > (unsigned)rows || tz->count > NOVA_WM_WELCOME_TZ_ROWS ||
            tz->selected > tz->count || tz->headline[sizeof(tz->headline) - 1] ||
            tz->find[sizeof(tz->find) - 1] || tz->reserved[0] || tz->reserved[1] || tz->reserved[2])
            return false;
        for (unsigned i = 0; i < tz->count; ++i)
            if (tz->rows[i][sizeof(tz->rows[i]) - 1]) return false;
        WelcomePaintSidebar(c, p.page, p.shortcut != 0, paint_snapshot_icon, &asset);
        WelcomePaintTimezone(c, p.shortcut != 0, tz->headline, tz->find, tz->count, tz->selected,
                             timezone_row, tz);
        break;
    }
    case NOVA_WM_WELCOME_KEYBOARD: {
        const NovaWmWelcomeKeyboard *kbd = data;
        int rows = WelcomeKeyboardList(c).h / WELCOME_LIST_ROW_H;
        if (rows < 0 || kbd->count > (unsigned)rows || kbd->count > NOVA_WM_WELCOME_KBD_ROWS ||
            kbd->selected > kbd->count || kbd->test_count > NOVA_WM_WELCOME_KBD_TEST)
            return false;
        for (unsigned i = 0; i < kbd->count; i++)
            if (kbd->rows[i][sizeof(kbd->rows[i]) - 1]) return false;
        for (unsigned i = 0; i < kbd->test_count; i++) {
            NovaWmWelcomeGlyph glyph = kbd->test[i];
            if (glyph.base >= 0x7F || (glyph.base && glyph.base < ' ') || (!glyph.base && glyph.accent))
                return false;
        }
        WelcomePaintSidebar(c, p.page, p.shortcut != 0, paint_snapshot_icon, &asset);
        WelcomePaintKeyboard(c, p.shortcut != 0, kbd->count, kbd->selected, keyboard_row, kbd,
                             kbd->test, kbd->test_count);
        break;
    }
    case NOVA_WM_WELCOME_DISPLAY: {
        const NovaWmWelcomeDisplay *display = data;
        if (display->count > NOVA_WM_WELCOME_MODE_COUNT || display->selected > display->count ||
            display->headline[sizeof(display->headline) - 1])
            return false;
        for (unsigned i = 0; i < display->count; i++)
            if (display->modes[i][sizeof(display->modes[i]) - 1]) return false;
        WelcomePaintSidebar(c, p.page, false, paint_snapshot_icon, &asset);
        WelcomePaintDisplay(c, display);
        break;
    }
    case NOVA_WM_WELCOME_FINISH: {
        const NovaWmWelcomeFinish *finish = data;
        if (finish->headline[sizeof(finish->headline) - 1]) return false;
        WelcomePaintSidebar(c, p.page, false, paint_snapshot_icon, &asset);
        WelcomePaintFinish(c, finish);
        break;
    }
    default:
        WelcomePaintEarly(c, p.page, false, p.name, p.name_bytes, paint_snapshot_icon, &asset);
    }
    return true;
}
