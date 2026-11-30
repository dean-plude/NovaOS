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
    return page <= NOVA_WM_WELCOME_NAME && !first && !tz_only && !kbd_only;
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

bool WelcomeMakePaintSnapshot(GdiRect c, unsigned page, const char *name, unsigned name_bytes,
                              uint64_t generation, unsigned scale, WelcomeExportIcon export_icon,
                              void *dst, size_t capacity, size_t *written)
{
    if (!generation || !valid_client(c) || page > NOVA_WM_WELCOME_NAME ||
        (scale != 1 && scale != 2) || !export_icon || !dst || !written ||
        (uintptr_t)dst % _Alignof(uint32_t) || capacity < sizeof(NovaWmWelcomePaint) + icon_tail(scale))
        return false;
    if (page == NOVA_WM_WELCOME_INTRO) { name = ""; name_bytes = 0; }
    if (!valid_name(name, name_bytes)) return false;
    NovaWmWelcomePaint paint = {
        .generation = generation, .width = (uint32_t)c.w, .height = (uint32_t)c.h,
        .scale = scale, .page = page, .name_bytes = name_bytes,
    };
    __builtin_memcpy(paint.name, name, name_bytes);
    uint32_t *pixels = (uint32_t *)((char *)dst + sizeof(paint));
    export_icon(scale, &paint.icon, pixels);
    __builtin_memcpy(dst, &paint, sizeof(paint));
    *written = sizeof(paint) + (paint.icon.kind == NOVA_WM_ICON_ARGB ? icon_tail(scale) : 0);
    return true;
}

typedef struct { const NovaWmIconPaint *icon; const uint32_t *pixels; } WelcomeSnapshotIcon;

static void paint_snapshot_icon(void *context, int x, int y, int size)
{
    const WelcomeSnapshotIcon *asset = context;
    AppPaintIcon(asset->icon, asset->pixels, x, y, size);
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
        p.page > NOVA_WM_WELCOME_NAME || (p.page == NOVA_WM_WELCOME_INTRO && p.name_bytes) ||
        p.reserved || p.reserved_tail[0] || p.reserved_tail[1] || p.reserved_tail[2] ||
        !valid_name(p.name, p.name_bytes))
        return false;
    if (p.icon.kind == NOVA_WM_ICON_ARGB) {
        if (bytes != sizeof(p) + icon_tail(p.scale)) return false;
    } else if (p.icon.kind != NOVA_WM_ICON_APP || p.icon.app_id != APP_WELCOME ||
               p.icon.label[sizeof(p.icon.label) - 1] || bytes != sizeof(p)) {
        return false;
    }
    WelcomeSnapshotIcon asset = { &p.icon, (const uint32_t *)((const char *)packet + sizeof(p)) };
    WelcomePaintEarly(c, p.page, false, p.name, p.name_bytes, paint_snapshot_icon, &asset);
    return true;
}
