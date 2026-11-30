/* Draw-only Settings navigation and stock pages. */
#include "settings_view.h"
#include "icon_view.h"
#include "ui_button.h"
#include "ui_scroll_view.h"

void SettingsPaintValueRow(int x, int y, int w, const char *label, const char *value)
{
    GdiRoundRect(RECT(x, y, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, y + 14, label, UI_TEXT);
    GdiTextT(x + w - 16 - GdiTextW(value), y + 14, value, UI_TEXT2);
}

static const char *sound_percent(uint32_t volume, char text[16])
{
    unsigned percent = (unsigned)((volume * UINT64_C(100) + 32768) / 65536);
    char *p = text + 16;
    *--p = 0;
    *--p = '%';
    do {
        *--p = (char)('0' + percent % 10);
        percent /= 10;
    } while (percent);
    return p;
}

static void paint_sound_row(int x, int y, int w, const NovaWmSettingsSoundDevice *a)
{
    bool primary = a->flags & NOVA_WM_SETTINGS_SOUND_DEFAULT;
    GdiColor slider = a->flags & NOVA_WM_SETTINGS_SOUND_MUTED ? UI_TEXT2 : UI_ACCENT;
    GdiRoundRect(RECT(x, y, w, SETTINGS_SOUND_CARD), 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundRect(RECT(x + 16, y + 14, 16, 16), 8, primary ? UI_ACCENT : UI_LINE, GDI_TRANSPARENT);
    GdiRoundRect(RECT(x + 18, y + 16, 12, 12), 6, UI_CARD, GDI_TRANSPARENT);
    if (primary) GdiRoundRect(RECT(x + 20, y + 18, 8, 8), 4, UI_ACCENT, GDI_TRANSPARENT);
    GdiTextT(x + 44, y + 14, a->name, UI_TEXT);
    int sx = SettingsSoundSliderX(x, w), fill = (int)((UINT64)SETTINGS_SOUND_SLIDER * a->volume / 65536);
    int lx = sx - 20 - GdiTextW("Default");
    if (primary && lx >= x + 44 + GdiTextW(a->name) + 16) GdiTextT(lx, y + 14, "Default", UI_TEXT2);
    GdiRoundRect(RECT(sx, y + 20, SETTINGS_SOUND_SLIDER, 4), 2, UI_LINE, GDI_TRANSPARENT);
    if (fill > 0) GdiRoundRect(RECT(sx, y + 20, fill, 4), 2, slider, GDI_TRANSPARENT);
    GdiRoundRect(RECT(sx + fill - 7, y + 15, 14, 14), 7, slider, GDI_TRANSPARENT);
    char percent[16];
    const char *label = a->flags & NOVA_WM_SETTINGS_SOUND_MUTED ? "Muted" : sound_percent(a->volume, percent);
    GdiTextT(x + w - 16 - GdiTextW(label), y + 14, label, UI_TEXT2);
}

int SettingsSoundBodyHeight(const NovaWmSettingsSoundInfo *a)
{
    return SettingsSoundInputY((int)a->output_count) + SETTINGS_SOUND_HEAD +
           (a->input_count ? (int)a->input_count : 1) * SETTINGS_SOUND_ROW;
}

int SettingsPaintSoundInfo(const NovaWmSettingsSoundInfo *a, int x, int y, int w)
{
    GdiTextBold(x, y, "Output: choose where to play sound", UI_TEXT);
    for (unsigned i = 0; i < a->output_count; ++i)
        paint_sound_row(x, y + SETTINGS_SOUND_HEAD + (int)i * SETTINGS_SOUND_ROW, w, &a->output[i]);
    if (!a->output_count) SettingsPaintValueRow(x, y + SETTINGS_SOUND_HEAD, w, "No output devices found", "");
    int iy = y + SettingsSoundInputY((int)a->output_count);
    GdiTextBold(x, iy, "Input: choose a device for speaking or recording", UI_TEXT);
    for (unsigned i = 0; i < a->input_count; ++i)
        paint_sound_row(x, iy + SETTINGS_SOUND_HEAD + (int)i * SETTINGS_SOUND_ROW, w, &a->input[i]);
    if (!a->input_count) SettingsPaintValueRow(x, iy + SETTINGS_SOUND_HEAD, w, "No input devices found", "");
    return y + SettingsSoundBodyHeight(a);
}

void SettingsPaintDisplayOverview(int x, int y, int w, const char *resolution, const char *scale)
{
    GdiTextBold(x, y, "Scale & layout", UI_TEXT);
    SettingsPaintValueRow(x, y + 26, w, "Display resolution", resolution);
    SettingsPaintValueRow(x, y + 76, w, "Scale", scale);
}

void SettingsPaintDisplayChip(int x, int y, const char *text, bool active)
{
    GdiRoundRect(RECT(x, y, SETTINGS_DISPLAY_CHIP_W, SETTINGS_DISPLAY_CHIP_H), 6,
                 active ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
    GdiTextCenter(x, y + 8, SETTINGS_DISPLAY_CHIP_W, text, active ? GDI_WHITE : UI_TEXT);
}

static int dpi_height(void)
{
    return 26 + SETTINGS_DISPLAY_CHIP_H + SETTINGS_DISPLAY_CHIP_GAP + 18;
}

int SettingsPaintDisplayFooter(int x, int y, int w, int dpi, const char *driver, const char *adapter, bool flip)
{
    if (dpi) {
        GdiTextBold(x, y, "DPI for DPI-aware apps", UI_TEXT);
        int next = x + SETTINGS_DISPLAY_CHIP_W + SETTINGS_DISPLAY_CHIP_GAP;
        SettingsPaintDisplayChip(x, y + 26, "96 (100%)", dpi == 96);
        SettingsPaintDisplayChip(next, y + 26, "192 (200%)", dpi == 192);
        y += dpi_height();
    }
    GdiTextBold(x, y, "Display adapter", UI_TEXT);
    y += 26;
    SettingsPaintValueRow(x, y, w, "Driver", driver);
    y += 50;
    if (adapter) {
        SettingsPaintValueRow(x, y, w, "Adapter", adapter);
        y += 50;
    }
    SettingsPaintValueRow(x, y, w, "Presentation", flip ? "Back buffer, page flipping" : "Back buffer, copied to the screen");
    return y + 44;
}

int SettingsDisplayBodyHeight(const NovaWmSettingsDisplayInfo *info, int width)
{
    int height = SETTINGS_DISPLAY_MODE_Y + SettingsDisplayModeHeight((int)info->mode_count, SettingsDisplayColumns(width));
    if (info->dpi) height += dpi_height();
    return height + 26 + 50 + (info->flags & NOVA_WM_SETTINGS_DISPLAY_ADAPTER ? 50 : 0) + 44;
}

void SettingsPaintSystemInfo(const NovaWmSettingsSystemInfo *info, int x, int y, int w)
{
    GdiRoundRect(RECT(x, y, w, 96), 8, UI_CARD, GDI_TRANSPARENT);
    GdiRoundGradV(RECT(x + 20, y + 20, 88, 56), 6, GDI_C(0x3A, 0x8A, 0xF0), GDI_C(0x2A, 0xC8, 0xC8));
    GdiTextLarge(x + 128, y + 20, "NOVA-PC", UI_TEXT);
    GdiTextT(x + 128, y + 54, info->version, UI_TEXT2);
    y += 112;
    SettingsPaintValueRow(x, y, w, "Processor", info->cpu);           y += 50;
    SettingsPaintValueRow(x, y, w, "Installed memory", info->memory); y += 50;
    SettingsPaintValueRow(x, y, w, "System type", "64-bit operating system, x64 processor"); y += 50;
    SettingsPaintValueRow(x, y, w, "Uptime", info->uptime);
}

static void recovery_row(int x, int y, int w, const char *label, const char *about, int buttons)
{
    GdiRoundRect(RECT(x, y, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, y + 14, label, UI_TEXT);
    int ax = x + 16 + GdiTextW(label) + 16;
    if (ax + GdiTextW(about) < x + w - 16 - buttons * (SETTINGS_REC_BTN_W + 8))
        GdiTextT(ax, y + 14, about, UI_TEXT2);
}

int SettingsPaintRecovery(int x, int y, int w, bool confirm, const char *note)
{
    int ry = y + SETTINGS_REC_DY;
    GdiTextT(x, ry, "Recovery", UI_TEXT);
    ry += 28;
    if (confirm) {
        recovery_row(x, ry, w, "Reset this PC?", "Apps and settings are removed; your files and accounts stay.", 2);
        UiPaintButton(r_rec_cancel(x, y, w), "Cancel", false);
        UiPaintButton(r_rec_reset(x, y, w), "Reset", true);
    } else {
        recovery_row(x, ry, w, "Reset this PC", "Remove apps and settings, keep your files", 1);
        UiPaintButton(r_rec_reset(x, y, w), "Reset PC", false);
    }
    ry += 50;
    recovery_row(x, ry, w, "Advanced startup", "Restart into safe mode, startup repair or the previous version", 1);
    UiPaintButton(r_rec_restart(x, y, w), "Restart now", false);
    if (note[0]) {
        GdiTextT(x, ry + 54, note, UI_TEXT2);
        return ry + 54 + GDI_FONT_H;
    }
    return ry + 44;
}

static GdiRect intersection(GdiRect a, GdiRect b)
{
    int x = a.x > b.x ? a.x : b.x, y = a.y > b.y ? a.y : b.y;
    int x1 = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    int y1 = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    return RECT(x, y, x1 > x ? x1 - x : 0, y1 > y ? y1 - y : 0);
}

void SettingsPaintSidebar(const NovaWmSettingsNavigation *nav, GdiRect c, const SettingsFrame *f)
{
    GdiFillRect(RECT(c.x, c.y, f->side, c.h), UI_PANEL);
    GdiFillRect(RECT(c.x + f->side - 1, c.y, 1, c.h), UI_LINE);
    if (!f->slim) {
        GdiTextLarge(c.x + 20, c.y + 16, "Settings", UI_TEXT);
        GdiRect b = RECT(c.x + 12, c.y + SETTINGS_FIND_Y, f->side - 24, SETTINGS_FIND_H);
        GdiRoundRect(b, 6, UI_BG, GDI_TRANSPARENT);
        GdiRoundBorderAlpha(b, 6, nav->find ? UI_ACCENT : GDI_WHITE, nav->find ? 200 : 30);
        AppDrawGlyph(GL_SEARCH, b.x + b.w - 26, b.y + 8, 16, UI_TEXT2);
        int ty = b.y + (b.h - GDI_FONT_H) / 2;
        if (nav->query[0] || nav->find) GdiTextT(b.x + 10, ty, nav->query, UI_TEXT);
        else GdiTextT(b.x + 10, ty, "Find a setting", UI_TEXT3);
        if (nav->find) GdiFillRect(RECT(b.x + 10 + GdiTextW(nav->query) + 1, b.y + 7, 2, b.h - 14), UI_ACCENT);
    }

    int top = SettingsNavTop(f);
    GdiRect old = GdiClipRect(), list = RECT(c.x, c.y + top, f->side - 1, c.h - top);
    if (GdiInClip(list)) {
        GdiSetClip(intersection(old, list));
        for (unsigned i = 0; i < nav->count; i++) {
            const NovaWmSettingsNavRow *row = &nav->rows[i];
            int y = c.y + top + (int)i * SETTINGS_ITEM_H - nav->bar.pos;
            bool on = row->current != 0;
            if (on) {
                GdiRoundRect(RECT(c.x + 8, y, f->side - 16, SETTINGS_ITEM_H - 4), 4, UI_HOVER, GDI_TRANSPARENT);
                GdiRoundRect(RECT(c.x + 8, y + 9, 3, 14), 1, UI_ACCENT, GDI_TRANSPARENT);
            }
            AppDrawGlyph((Glyph)row->glyph, f->slim ? c.x + (f->side - 16) / 2 : c.x + 22,
                         y + 8, 16, on ? UI_TEXT : UI_TEXT2);
            if (!f->slim) GdiTextT(c.x + 48, y + 8, row->label, on ? UI_TEXT : UI_TEXT2);
        }
        if (!nav->count) GdiTextT(c.x + 20, c.y + top + 8, "No results", UI_TEXT3);
        GdiSetClip(old);
    }
    UiPaintScrollbar(&nav->bar, c);
}

static bool terminated(const char *s, size_t cap)
{
    for (size_t i = 0; i < cap; i++)
        if (!s[i]) return true;
    return false;
}

static bool valid_bar(const NovaWmScrollPaint *bar, int max, GdiRect r)
{
    int page = r.h > 0 ? r.h : 1;
    if (bar->max != max || bar->page != page || bar->pos < 0 || bar->pos > UiScrollMaxPosition(max, page) ||
        bar->flags != NOVA_WM_SCROLL_VERTICAL || bar->held > UI_SB_DOWN)
        return false;
    if (max <= page)
        return !bar->x && !bar->y && !bar->width && !bar->height && !bar->held;
    return bar->x == r.x && bar->y == r.y && bar->width == r.w && bar->height == r.h;
}

static bool valid_navigation(const NovaWmSettingsNavigation *nav, GdiRect c, const SettingsFrame *f)
{
    int top = SettingsNavTop(f);
    if (nav->count > NOVA_WM_SETTINGS_MAX_NAV || nav->find > 1 || !terminated(nav->query, sizeof(nav->query)) ||
        !valid_bar(&nav->bar, (int)nav->count * SETTINGS_ITEM_H + 8,
                   RECT(f->side - 1 - UI_SB_W, top, UI_SB_W, c.h - top)))
        return false;
    for (unsigned i = 0; i < nav->count; i++) {
        const NovaWmSettingsNavRow *r = &nav->rows[i];
        if (r->glyph > GL_BLUETOOTH || r->current > 1 || !terminated(r->label, sizeof(r->label)))
            return false;
    }
    return true;
}

static bool valid_snapshot(const NovaWmSettingsSystemPaint *p, uint64_t gen, GdiRect c, const SettingsFrame *f)
{
    if (!p || !gen || p->generation != gen || p->width != c.w || p->height != c.h ||
        (p->scale != 1 && p->scale != 2) || p->scale != (uint32_t)GdiScale() ||
        p->content_pos < 0 || p->content_pos > 32768 || !valid_navigation(&p->navigation, c, f))
        return false;
    int range = f->py - f->view.y + SETTINGS_SYSTEM_BODY_H + 24;
    if (!valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f->view.y, UI_SB_W, f->view.h)))
        return false;
    const NovaWmSettingsSystemInfo *info = &p->system;
    return terminated(info->cpu, sizeof(info->cpu)) && terminated(info->memory, sizeof(info->memory)) &&
           terminated(info->uptime, sizeof(info->uptime)) && terminated(info->version, sizeof(info->version));
}

bool SettingsPaintSystemSnapshot(const NovaWmSettingsSystemPaint *p, uint64_t generation, GdiRect c)
{
    if (!SettingsClientPaintFits(c)) return false;
    SettingsFrame f = SettingsFrameOf(c);
    if (!valid_snapshot(p, generation, c, &f)) return false;

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "System", UI_TEXT);

    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        int top = c.y + f.py - p->content_pos;
        SettingsPaintSystemInfo(&p->system, c.x + f.px, top, f.pw);
        SettingsPaintRecovery(c.x + f.px, top, f.pw, false, "");
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}

static bool valid_display_snapshot(const NovaWmSettingsDisplayPaint *p, uint64_t gen, GdiRect c, const SettingsFrame *f)
{
    if (!p || !gen || p->generation != gen || p->width != c.w || p->height != c.h ||
        (p->scale != 1 && p->scale != 2) || p->scale != (uint32_t)GdiScale() ||
        p->content_pos < 0 || p->content_pos > 32768 || !valid_navigation(&p->navigation, c, f))
        return false;
    const NovaWmSettingsDisplayInfo *info = &p->display;
    if (info->reserved || info->mode_count > NOVA_WM_SETTINGS_DISPLAY_MAX_MODES ||
        (info->flags & ~(NOVA_WM_SETTINGS_DISPLAY_ADAPTER | NOVA_WM_SETTINGS_DISPLAY_PAGE_FLIP)) ||
        (p->scale == 1 ? info->dpi != 0 : info->dpi != 96 && info->dpi != 192) ||
        !terminated(info->resolution, sizeof(info->resolution)) || !terminated(info->scale, sizeof(info->scale)) ||
        !terminated(info->driver, sizeof(info->driver)) || !terminated(info->adapter, sizeof(info->adapter)))
        return false;
    for (unsigned i = 0; i < info->mode_count; i++)
        if (info->modes[i].active > 1 || !terminated(info->modes[i].text, sizeof(info->modes[i].text)))
            return false;

    int range = f->py - f->view.y + SettingsDisplayBodyHeight(info, f->pw) + 24;
    return valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f->view.y, UI_SB_W, f->view.h));
}

static void paint_display(const NovaWmSettingsDisplayInfo *info, int x, int y, int w)
{
    SettingsPaintDisplayOverview(x, y, w, info->resolution, info->scale);
    GdiTextBold(x, y + SETTINGS_DISPLAY_MODE_Y - 26, "Resolution", UI_TEXT);
    y += SETTINGS_DISPLAY_MODE_Y;
    int cols = SettingsDisplayColumns(w), step = SETTINGS_DISPLAY_CHIP_W + SETTINGS_DISPLAY_CHIP_GAP;
    for (int i = 0; i < (int)info->mode_count; i++) {
        int cx = x + i % cols * step;
        int cy = y + i / cols * (SETTINGS_DISPLAY_CHIP_H + SETTINGS_DISPLAY_CHIP_GAP);
        SettingsPaintDisplayChip(cx, cy, info->modes[i].text, info->modes[i].active);
    }
    y += SettingsDisplayModeHeight((int)info->mode_count, cols);
    const char *adapter = info->flags & NOVA_WM_SETTINGS_DISPLAY_ADAPTER ? info->adapter : NULL;
    SettingsPaintDisplayFooter(x, y, w, (int)info->dpi, info->driver, adapter,
                             info->flags & NOVA_WM_SETTINGS_DISPLAY_PAGE_FLIP);
}

bool SettingsPaintDisplaySnapshot(const NovaWmSettingsDisplayPaint *p, uint64_t generation, GdiRect c)
{
    if (!SettingsClientPaintFits(c)) return false;
    SettingsFrame f = SettingsFrameOf(c);
    if (!valid_display_snapshot(p, generation, c, &f)) return false;

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "Display", UI_TEXT);

    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        paint_display(&p->display, c.x + f.px, c.y + f.py - p->content_pos, f.pw);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}

static bool valid_sound_devices(const NovaWmSettingsSoundDevice *devices, unsigned count)
{
    if (count > NOVA_WM_SETTINGS_SOUND_DEVICES) return false;
    for (unsigned i = 0; i < count; ++i) {
        const NovaWmSettingsSoundDevice *a = &devices[i];
        if (a->volume > 65536 || (a->flags & ~(NOVA_WM_SETTINGS_SOUND_DEFAULT | NOVA_WM_SETTINGS_SOUND_MUTED)) ||
            !terminated(a->name, sizeof(a->name)))
            return false;
    }
    return true;
}

bool SettingsPaintSoundSnapshot(const NovaWmSettingsSoundPaint *p, uint64_t generation, GdiRect c)
{
    if (!p || !generation || p->generation != generation || !SettingsClientPaintFits(c) ||
        p->width != c.w || p->height != c.h ||
        (p->scale != 1 && p->scale != 2) || p->scale != (uint32_t)GdiScale() ||
        p->content_pos < 0 || p->content_pos > 32768 ||
        !valid_sound_devices(p->sound.output, p->sound.output_count) ||
        !valid_sound_devices(p->sound.input, p->sound.input_count))
        return false;

    SettingsFrame f = SettingsFrameOf(c);
    int range = f.py - f.view.y + SettingsSoundBodyHeight(&p->sound) + 24;
    if (!valid_navigation(&p->navigation, c, &f) ||
        !valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f.view.y, UI_SB_W, f.view.h)))
        return false;

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "Sound", UI_TEXT);
    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        SettingsPaintSoundInfo(&p->sound, c.x + f.px, c.y + f.py - p->content_pos, f.pw);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}

int SettingsStorageFill(int width, UINT64 used, UINT64 total)
{
    int fill = total ? (int)((UINT64)width * used / total) : 0;
    return fill <= 0 ? 0 : fill < 8 ? 8 : fill;
}

static void storage_card(int x, int y, int w, const char *title, const char *detail, int fill)
{
    GdiRoundRect(RECT(x, y, w, 92), 8, UI_CARD, GDI_TRANSPARENT);
    GdiTextBold(x + 16, y + 14, title, UI_TEXT);
    GdiTextT(x + 16, y + 38, detail, UI_TEXT2);
    GdiRoundRect(RECT(x + 16, y + 66, w - 32, 8), 4, UI_HOVER, GDI_TRANSPARENT);
    if (fill > 0)
        GdiRoundRect(RECT(x + 16, y + 66, fill, 8), 4, UI_ACCENT, GDI_TRANSPARENT);
}

int SettingsPaintStorage(const NovaWmSettingsStorageInfo *storage, int x, int y, int w)
{
    storage_card(x, y, w, "Memory (RAM)", storage->memory.text, (int)storage->memory.fill);
    storage_card(x, y + 108, w, "Local Disk (C:)", storage->disk_text, (int)storage->disk_fill);
    return y + SETTINGS_STORAGE_BODY_H;
}

static bool valid_storage_snapshot(const NovaWmSettingsStoragePaint *p, uint64_t gen, GdiRect c, const SettingsFrame *f)
{
    if (!p || !gen || p->generation != gen || p->width != c.w || p->height != c.h ||
        (p->scale != 1 && p->scale != 2) || p->scale != (uint32_t)GdiScale() ||
        p->content_pos < 0 || p->content_pos > 32768 || !valid_navigation(&p->navigation, c, f))
        return false;
    const NovaWmSettingsStorageInfo *storage = &p->storage;
    uint32_t width = (uint32_t)f->pw - 32u;
    if (storage->reserved || storage->memory.reserved || storage->disk_fill > width || storage->memory.fill > width ||
        (storage->memory.fill && storage->memory.fill < 8) || (storage->disk_fill && storage->disk_fill < 8) ||
        !terminated(storage->memory.text, sizeof(storage->memory.text)) ||
        !terminated(storage->disk_text, sizeof(storage->disk_text)))
        return false;

    int range = f->py - f->view.y + SETTINGS_STORAGE_BODY_H + 24;
    return valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f->view.y, UI_SB_W, f->view.h));
}

bool SettingsPaintStorageSnapshot(const NovaWmSettingsStoragePaint *p, uint64_t generation, GdiRect c)
{
    if (!SettingsClientPaintFits(c)) return false;
    SettingsFrame f = SettingsFrameOf(c);
    if (!valid_storage_snapshot(p, generation, c, &f)) return false;

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "Storage", UI_TEXT);

    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        SettingsPaintStorage(&p->storage, c.x + f.px, c.y + f.py - p->content_pos, f.pw);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}

int SettingsPaintAbout(const char *version, int x, int y, int w)
{
    GdiTextLarge(x, y, "NovaOS", UI_TEXT);             y += 40;
    GdiTextT(x, y, version, UI_TEXT2); y += 34;
    SettingsPaintValueRow(x, y, w, "Kernel", "Nova, NT-style syscalls (Win10 1903 ABI)"); y += 50;
    SettingsPaintValueRow(x, y, w, "Desktop", "Kernel GDI + window manager");            y += 50;
    SettingsPaintValueRow(x, y, w, "UI font", "Inter 4.1 (SIL OFL 1.1)");                 y += 50;
    SettingsPaintValueRow(x, y, w, "Monospace font", "Cascadia Mono (SIL OFL 1.1)");
    return y + 44;
}

bool SettingsPaintAboutSnapshot(const NovaWmSettingsAboutPaint *p, uint64_t generation, GdiRect c)
{
    if (!p || !generation || p->generation != generation || !SettingsClientPaintFits(c) ||
        p->width != c.w || p->height != c.h ||
        (p->scale != 1 && p->scale != 2) || p->scale != (uint32_t)GdiScale() ||
        p->content_pos < 0 || p->content_pos > 32768 || !terminated(p->version, sizeof(p->version)))
        return false;

    SettingsFrame f = SettingsFrameOf(c);
    int range = f.py - f.view.y + SETTINGS_ABOUT_BODY_H + 24;
    if (!valid_navigation(&p->navigation, c, &f) ||
        !valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f.view.y, UI_SB_W, f.view.h)))
        return false;

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "About", UI_TEXT);
    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        SettingsPaintAbout(p->version, c.x + f.px, c.y + f.py - p->content_pos, f.pw);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}
