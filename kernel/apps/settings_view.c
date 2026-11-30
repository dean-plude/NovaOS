/* Draw-only Settings navigation and stock pages. */
#include "settings_view.h"
#include "icon_view.h"
#include "ui_button.h"
#include "ui_scroll_view.h"
#include "../wm/wallpaper_view.h"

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
    int height = SettingsDisplayModesY(info->head_count != 0) + SettingsDisplayModeHeight((int)info->mode_count, SettingsDisplayColumns(width));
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
    if (p->recovery_confirm > 1 || !terminated(p->recovery_note, sizeof(p->recovery_note))) return false;
    int range = f->py - f->view.y + SettingsSystemBodyHeight(p->recovery_note[0] != 0) + 24;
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
        SettingsPaintRecovery(c.x + f.px, top, f.pw, p->recovery_confirm != 0, p->recovery_note);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}

void SettingsPaintDisplayArrangeCard(int x, int y, int w)
{
    GdiTextBold(x, y, "Arrange displays", UI_TEXT);
    GdiRoundRect(RECT(x, y + SETTINGS_DISPLAY_ARRANGE_Y, w, SETTINGS_DISPLAY_ARRANGE_H), 8,
                 UI_CARD, GDI_TRANSPARENT);
}

void SettingsPaintDisplayHead(GdiRect r, unsigned number, bool active)
{
    char label[2] = { (char)('1' + number), '\0' };
    GdiRoundRect(RECT(r.x + 1, r.y + 1, r.w - 2, r.h - 2), 4, active ? UI_ACCENT : UI_HOVER,
                 active ? GDI_WHITE : UI_LINE);
    GdiTextLarge(r.x + (r.w - GdiTextLargeW(label)) / 2, r.y + r.h / 2 - 15, label, active ? GDI_WHITE : UI_TEXT);
}

void SettingsPaintDisplaySelected(int x, int y, int w, const char *label, const char *resolution)
{
    y += SETTINGS_DISPLAY_SELECTED_Y;
    GdiTextBold(x, y, label, UI_TEXT);
    SettingsPaintValueRow(x, y + 26, w, "Resolution", resolution);
}

static bool valid_arrangement(const NovaWmSettingsDisplayInfo *info, int width)
{
    bool dragging = info->flags & NOVA_WM_SETTINGS_DISPLAY_DRAG;
    if (!info->head_count) return !info->selected_head && !dragging;
    if (dragging && !info->selected_head) return false;
    if (info->head_count < 2 || info->head_count > NOVA_WM_SETTINGS_DISPLAY_MAX_HEADS ||
        info->selected_head >= info->head_count || !terminated(info->selected_label, sizeof(info->selected_label)))
        return false;
    for (unsigned i = 0; i < info->head_count; ++i) {
        const NovaWmSettingsDisplayHead *r = &info->heads[i];
        if (r->width < 0 || r->height < 0 || r->width > width || r->height > SETTINGS_DISPLAY_ARRANGE_H)
            return false;
        if (dragging && i == info->selected_head) {
            if (r->x < -65536 || r->x > 65536 || r->y < -65536 || r->y > 65536) return false;
            continue;
        }
        if (r->x < 0 || r->y < SETTINGS_DISPLAY_ARRANGE_Y ||
            (INT64)r->x + r->width > width ||
            (INT64)r->y + r->height > SETTINGS_DISPLAY_ARRANGE_Y + SETTINGS_DISPLAY_ARRANGE_H)
            return false;
    }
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
        (info->flags & ~(NOVA_WM_SETTINGS_DISPLAY_ADAPTER | NOVA_WM_SETTINGS_DISPLAY_PAGE_FLIP |
                         NOVA_WM_SETTINGS_DISPLAY_DRAG)) ||
        (info->head_count ? info->dpi && info->dpi != 96 && info->dpi != 192 :
         p->scale == 1 ? info->dpi != 0 : info->dpi != 96 && info->dpi != 192) ||
        !valid_arrangement(info, f->pw) ||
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
    if (info->head_count) {
        SettingsPaintDisplayArrangeCard(x, y, w);
        for (unsigned i = 0; i < info->head_count; ++i) {
            const NovaWmSettingsDisplayHead *head = &info->heads[i];
            SettingsPaintDisplayHead(RECT(x + head->x, y + head->y, head->width, head->height),
                                     i, i == info->selected_head);
        }
        SettingsPaintDisplaySelected(x, y, w, info->selected_label, info->resolution);
    } else SettingsPaintDisplayOverview(x, y, w, info->resolution, info->scale);
    int modes = SettingsDisplayModesY(info->head_count != 0);
    GdiTextBold(x, y + modes - 26, "Resolution", UI_TEXT);
    y += modes;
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

SettingsBackgroundLayout SettingsBackgroundLayoutOf(int x, int y, int w, unsigned pictures, unsigned candidates)
{
    int cols = w / 180 > 4 ? w / 180 : 4;
    int pw = (w - (cols - 1) * 12) / cols;
    int ph = pw * 9 / 16;
    int theme_y = y + SETTINGS_DISPLAY_CHIP_H + 16;
    int picture_y = theme_y + 26 + SETTINGS_THEME_CARD_H + 30 + 22 + 26;
    int rows = ((int)pictures + cols - 1) / cols;
    int add_y = picture_y + rows * (ph + 42) + (pictures ? 0 : 26) + 10;
    int bottom = add_y + 26 + (candidates ? (int)candidates * SETTINGS_BACKGROUND_ADD_ROW_H : 26);
    return (SettingsBackgroundLayout){x, w, theme_y, picture_y, add_y, bottom, cols, pw, ph};
}

GdiRect SettingsPersonalizationTabRect(int x, int y, unsigned tab)
{
    return RECT(x + (int)tab * 128, y, 120, SETTINGS_DISPLAY_CHIP_H);
}

GdiRect SettingsBackgroundThemeRect(const SettingsBackgroundLayout *a, unsigned theme)
{
    int cw = (a->w - (NOVA_WM_WALLPAPER_THEME_COUNT - 1) * 12) / NOVA_WM_WALLPAPER_THEME_COUNT;
    return RECT(a->x + (int)theme * (cw + 12), a->theme_y + 26, cw, SETTINGS_THEME_CARD_H + 30);
}

GdiRect SettingsBackgroundPictureRect(const SettingsBackgroundLayout *a, unsigned index)
{
    return RECT(a->x + ((int)index % a->cols) * (a->picture_w + 12),
                a->picture_y + ((int)index / a->cols) * (a->picture_h + 42),
                a->picture_w, a->picture_h + 30);
}

GdiRect SettingsBackgroundAddButton(int x, int y, int w)
{
    return RECT(x + w - 8 - 80, y + 4, 80, SETTINGS_BACKGROUND_ADD_ROW_H - 14);
}

void SettingsPaintPersonalizationTab(GdiRect r, unsigned index, bool active)
{
    GdiRoundRect(r, 6, active ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
    GdiTextCenter(r.x, r.y + 8, r.w, index ? "Icons" : "Background", active ? GDI_WHITE : UI_TEXT);
}

void SettingsPaintPersonalizationCard(GdiRect r, bool active)
{
    GdiRoundRect(r, 8, UI_CARD, active ? UI_ACCENT : GDI_TRANSPARENT);
    if (active) GdiRoundRect(RECT(r.x + 1, r.y + 1, r.w - 2, r.h - 2), 7, GDI_TRANSPARENT, UI_ACCENT);
}

void SettingsPaintBackgroundPicture(GdiRect r, const char *name, unsigned active, const UINT32 *thumbnail)
{
    SettingsPaintPersonalizationCard(r, active);
    int ph = r.h - 30;
    GdiRect t = RECT(r.x + 5, r.y + 5, r.w - 10, ph - 6);
    if (thumbnail) {
        WallpaperPaintCover(t, thumbnail, NOVA_WM_WALLPAPER_THUMB_WIDTH, NOVA_WM_WALLPAPER_THUMB_HEIGHT);
    } else {
        GdiRoundRect(t, 4, UI_HOVER, GDI_TRANSPARENT);
        GdiTextCenter(t.x, t.y + t.h / 2 - 8, t.w, "...", UI_TEXT2);
    }
    char label[48];
    size_t i = 0;
    char *dot = NULL;
    for (; i + 1 < sizeof(label) && name[i]; i++) {
        label[i] = name[i];
        if (name[i] == '.') dot = &label[i];
    }
    label[i] = '\0';
    if (dot) *dot = '\0';
    GdiTextT(r.x + 10, r.y + ph + 4, label, active ? UI_ACCENT : UI_TEXT);
}

void SettingsPaintBackgroundAddRow(int x, int y, int w, const char *name, const char *where)
{
    GdiRoundRect(RECT(x, y, w, SETTINGS_BACKGROUND_ADD_ROW_H - 6), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, y + 11, name, UI_TEXT);
    GdiRect b = SettingsBackgroundAddButton(x, y, w);
    int ww = GdiTextW(where);
    if (x + 16 + GdiTextW(name) + 24 < b.x - 16 - ww)
        GdiTextT(b.x - 16 - ww, y + 11, where, UI_TEXT2);
    UiPaintButton(b, "Add", true);
}

void SettingsPaintBackgroundPictureHeading(const SettingsBackgroundLayout *a, bool empty)
{
    GdiTextBold(a->x, a->picture_y - 26, "Picture", UI_TEXT);
    GdiTextT(a->x + 80, a->picture_y - 26,
             "The Aurora theme with your picture  -  C:\\Windows\\Web\\Wallpaper", UI_TEXT2);
    if (empty) GdiTextT(a->x, a->picture_y, "No pictures in C:\\Windows\\Web\\Wallpaper.", UI_TEXT2);
}

void SettingsPaintBackgroundAddHeading(const SettingsBackgroundLayout *a, bool empty)
{
    GdiTextBold(a->x, a->add_y, "Add a picture", UI_TEXT);
    if (empty)
        GdiTextT(a->x, a->add_y + 26,
                 "Save a PNG picture in Downloads, Pictures, Documents or Desktop to add it here.", UI_TEXT2);
}

size_t SettingsBackgroundAssetBytes(const NovaWmSettingsBackgroundPaint *p, unsigned slot)
{
    if (!p) return 0;
    if (slot) {
        return slot <= NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES && slot <= p->pictures &&
               p->picture[slot - 1].thumbnail == 1 ? sizeof(UINT32) * NOVA_WM_WALLPAPER_THUMB_PIXELS : 0;
    }
    const NovaWmWallpaperImage *image = &p->aurora;
    if (!image->adoption || image->reserved || !image->width || !image->height ||
        image->width > NOVA_WM_WALLPAPER_MAX_DIM || image->height > NOVA_WM_WALLPAPER_MAX_DIM ||
        !image->bytes || image->bytes > NOVA_WM_WALLPAPER_MAX_BYTES ||
        image->bytes != (size_t)image->width * image->height * sizeof(UINT32))
        return 0;
    return image->bytes;
}

static bool valid_background_snapshot(const NovaWmSettingsBackgroundPaint *p, uint64_t gen, GdiRect c,
                                      const SettingsFrame *f)
{
    if (!p || !gen || p->generation != gen || p->width != c.w || p->height != c.h ||
        (p->scale != 1 && p->scale != 2) || p->scale != (uint32_t)GdiScale() ||
        p->content_pos < 0 || p->content_pos > 32768 || !valid_navigation(&p->navigation, c, f) ||
        p->theme >= NOVA_WM_WALLPAPER_THEME_COUNT || p->pictures > NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES ||
        p->candidates > NOVA_WM_SETTINGS_BACKGROUND_MAX_CANDIDATES || p->reserved)
        return false;
    const NovaWmWallpaperImage *image = &p->aurora;
    if (image->adoption ? !SettingsBackgroundAssetBytes(p, 0)
                        : image->width || image->height || image->bytes || image->reserved)
        return false;
    for (unsigned i = 0; i < p->pictures; i++) {
        const NovaWmSettingsBackgroundPicture *pic = &p->picture[i];
        if (pic->active > 1 || pic->thumbnail > 1 || (pic->active && p->theme != NOVA_WM_WALLPAPER_AURORA) ||
            !terminated(pic->name, sizeof(pic->name)))
            return false;
    }
    for (unsigned i = 0; i < p->candidates; i++) {
        const NovaWmSettingsBackgroundCandidate *candidate = &p->candidate[i];
        if (!terminated(candidate->name, sizeof(candidate->name)) ||
            !terminated(candidate->folder, sizeof(candidate->folder)))
            return false;
    }
    SettingsBackgroundLayout a = SettingsBackgroundLayoutOf(0, 0, f->pw, p->pictures, p->candidates);
    int range = f->py - f->view.y + a.bottom + 24;
    return valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f->view.y, UI_SB_W, f->view.h));
}

static void paint_background(const NovaWmSettingsBackgroundPaint *p, int x, int y, int w,
                             const UINT32 *const *assets)
{
    for (unsigned i = 0; i < 2; i++)
        SettingsPaintPersonalizationTab(SettingsPersonalizationTabRect(x, y, i), i, i == 0);
    SettingsBackgroundLayout a = SettingsBackgroundLayoutOf(x, y, w, p->pictures, p->candidates);
    GdiTextBold(x, a.theme_y, "Theme", UI_TEXT);
    for (unsigned i = 0; i < NOVA_WM_WALLPAPER_THEME_COUNT; i++) {
        GdiRect r = SettingsBackgroundThemeRect(&a, i);
        SettingsPaintPersonalizationCard(r, i == p->theme);
        GdiRect preview = RECT(r.x + 6, r.y + 6, r.w - 12, SETTINGS_THEME_CARD_H - 12);
        const UINT32 *source = i == NOVA_WM_WALLPAPER_AURORA ? assets[0] : NULL;
        WallpaperPaintTheme(i, preview, source, (int)p->aurora.width, (int)p->aurora.height);
        WallpaperPaintPreviewDock(preview);
        GdiTextT(r.x + 10, r.y + SETTINGS_THEME_CARD_H + 2, WallpaperThemeName(i), UI_TEXT);
    }
    SettingsPaintBackgroundPictureHeading(&a, !p->pictures);
    for (unsigned i = 0; i < p->pictures; i++)
        SettingsPaintBackgroundPicture(SettingsBackgroundPictureRect(&a, i),
                                       p->picture[i].name, p->picture[i].active, assets[i + 1]);
    SettingsPaintBackgroundAddHeading(&a, !p->candidates);
    for (unsigned i = 0; i < p->candidates; i++)
        SettingsPaintBackgroundAddRow(x, a.add_y + 26 + (int)i * SETTINGS_BACKGROUND_ADD_ROW_H, w,
                                     p->candidate[i].name, p->candidate[i].folder);
}

bool SettingsPaintBackgroundSnapshot(const NovaWmSettingsBackgroundPaint *p, uint64_t generation, GdiRect c,
                                      SettingsGetBackgroundPixels pixels, void *context)
{
    if (!SettingsClientPaintFits(c)) return false;
    SettingsFrame f = SettingsFrameOf(c);
    if (!valid_background_snapshot(p, generation, c, &f)) return false;
    const UINT32 *assets[NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES + 1] = {0};
    for (unsigned i = 0; i <= p->pictures; i++) {
        if (SettingsBackgroundAssetBytes(p, i) && (!pixels || !(assets[i] = pixels(context, i))))
            return false;
    }

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "Personalization", UI_TEXT);

    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        paint_background(p, c.x + f.px, c.y + f.py - p->content_pos, f.pw, assets);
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
    return RECT(x + width - 8 - 96, y + 6, 96, 32);
}

int SettingsTimeBodyHeight(int width)
{
    int columns = SettingsTimeColumns(width);
    int rows = (NOVA_WM_SETTINGS_TIME_FORMATS + columns - 1) / columns;
    return SETTINGS_TIME_FORMATS_Y + rows * (SETTINGS_DISPLAY_CHIP_H + SETTINGS_DISPLAY_CHIP_GAP) + 10 + GDI_FONT_H;
}

static void paint_time_row(int x, int y, int w, const char *label, const char *value)
{
    GdiRoundRect(RECT(x, y, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, y + 14, label, UI_TEXT);
    GdiRect button = SettingsTimeChangeButton(x, y, w);
    GdiTextT(button.x - 16 - GdiTextW(value), y + 14, value, UI_TEXT2);
    UiPaintButton(button, "Change", false);
}

int SettingsPaintTimeInfo(const NovaWmSettingsTimeInfo *time, int x, int y, int w)
{
    GdiTextBold(x, y, "Region", UI_TEXT);
    SettingsPaintValueRow(x, y + 26, w, "Regional format", time->regional);
    GdiTextT(x, y + 76, "Dates, times, numbers and currency in programs started from now on", UI_TEXT2);
    paint_time_row(x, y + SETTINGS_TIME_ZONE_Y, w, "Time zone", time->zone);
    paint_time_row(x, y + SETTINGS_TIME_KEYBOARD_Y, w, "Keyboard", time->keyboard);
    GdiTextBold(x, y + SETTINGS_TIME_FORMATS_Y - 26, "Choose a format", UI_TEXT);

    int columns = SettingsTimeColumns(w);
    for (int i = 0; i < NOVA_WM_SETTINGS_TIME_FORMATS; ++i) {
        int cx = x + (i % columns) * (SETTINGS_TIME_CHIP_W + SETTINGS_DISPLAY_CHIP_GAP);
        int cy = y + SETTINGS_TIME_FORMATS_Y + (i / columns) * (SETTINGS_DISPLAY_CHIP_H + SETTINGS_DISPLAY_CHIP_GAP);
        bool active = time->active_format == (uint32_t)i + 1;
        GdiRoundRect(RECT(cx, cy, SETTINGS_TIME_CHIP_W, SETTINGS_DISPLAY_CHIP_H), 6,
                     active ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
        GdiTextCenter(cx, cy + 8, SETTINGS_TIME_CHIP_W, g_time_formats[i].label, active ? GDI_WHITE : UI_TEXT);
    }
    int bottom = y + SettingsTimeBodyHeight(w);
    GdiTextT(x, bottom - GDI_FONT_H, "Other locales: intl NAME in the Terminal (intl /list shows them)", UI_TEXT2);
    return bottom;
}

bool SettingsPaintTimeSnapshot(const NovaWmSettingsTimePaint *p, uint64_t generation, GdiRect c)
{
    if (!p || !generation || p->generation != generation || !SettingsClientPaintFits(c) ||
        p->width != c.w || p->height != c.h ||
        (p->scale != 1 && p->scale != 2) || p->scale != (uint32_t)GdiScale() ||
        p->content_pos < 0 || p->content_pos > 32768 ||
        p->time.active_format > NOVA_WM_SETTINGS_TIME_FORMATS || p->time.reserved ||
        !p->time.regional[0] || !terminated(p->time.regional, sizeof(p->time.regional)) ||
        !terminated(p->time.zone, sizeof(p->time.zone)) ||
        !terminated(p->time.keyboard, sizeof(p->time.keyboard)))
        return false;

    SettingsFrame f = SettingsFrameOf(c);
    int range = f.py - f.view.y + SettingsTimeBodyHeight(f.pw) + 24;
    if (!valid_navigation(&p->navigation, c, &f) ||
        !valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f.view.y, UI_SB_W, f.view.h)))
        return false;

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "Time & language", UI_TEXT);
    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        SettingsPaintTimeInfo(&p->time, c.x + f.px, c.y + f.py - p->content_pos, f.pw);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}

GdiRect SettingsPrinterRemove(int x, int y, int w, int i)  { return RECT(x + w - 16 - 96, y + i * SETTINGS_PRINTER_ROW_H + 12, 96, 32); }
GdiRect SettingsPrinterDefault(int x, int y, int w, int i) { return RECT(x + w - 16 - 96 - 12 - 136, y + i * SETTINGS_PRINTER_ROW_H + 12, 136, 32); }
int SettingsPrinterFormY(int y, int n) { return y + (n < 1 ? 1 : n > NOVA_WM_SETTINGS_PRINTER_ROWS ? NOVA_WM_SETTINGS_PRINTER_ROWS + 1 : n) * SETTINGS_PRINTER_ROW_H + 8; }
GdiRect SettingsPrinterAddress(int x, int ay, int w) { return RECT(x, ay + 70, w - 112, 32); }
GdiRect SettingsPrinterAdd(int x, int ay, int w) { return RECT(x + w - 100, ay + 70, 100, 32); }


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
        GdiRoundRect(RECT(x, ry, w, SETTINGS_PRINTER_ROW_H - 8), 8, UI_CARD, GDI_TRANSPARENT);
        AppDrawGlyph(GL_PRINTER, x + 16, ry + 14, 24, UI_TEXT2);
        GdiTextBold(x + 52, ry + 8, row->name, UI_TEXT);
        GdiTextT(x + 52, ry + 30, row->status, UI_TEXT2);
        if (!row->primary) UiPaintButton(SettingsPrinterDefault(x, y, w, i), "Set as default", false);
        UiPaintButton(SettingsPrinterRemove(x, y, w, i), "Remove", false);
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
    if (p->focused) GdiFillRect(RECT(b.x + 10 + GdiTextW(p->address) + 1, b.y + 7, 2, b.h - 14), UI_ACCENT);
    UiPaintButton(SettingsPrinterAdd(x, ay, w), "Add", true);
    if (p->error[0]) GdiTextT(x, ay + 112, p->error, GDI_C(0xE0, 0x60, 0x60));
    return y + SettingsPrinterBodyHeight(p);
}

bool SettingsPaintPrintersSnapshot(const NovaWmSettingsPrinterPaint *p, uint64_t generation, GdiRect c)
{
    if (!p || !generation || p->generation != generation || !SettingsClientPaintFits(c) ||
        p->width != c.w || p->height != c.h ||
        (p->scale != 1 && p->scale != 2) || p->scale != (uint32_t)GdiScale() ||
        p->content_pos < 0 || p->content_pos > 32768 || p->printers.count > NOVA_WM_SETTINGS_PRINTER_MAX ||
        p->printers.focused > 1 || !terminated(p->printers.address, sizeof(p->printers.address)) ||
        !terminated(p->printers.error, sizeof(p->printers.error)) ||
        !terminated(p->printers.more, sizeof(p->printers.more)))
        return false;
    for (unsigned i = 0; i < p->printers.count && i < NOVA_WM_SETTINGS_PRINTER_ROWS; ++i) {
        const NovaWmSettingsPrinterRow *row = &p->printers.rows[i];
        if (row->primary > 1 || !terminated(row->name, sizeof(row->name)) ||
            !terminated(row->status, sizeof(row->status)))
            return false;
    }
    SettingsFrame f = SettingsFrameOf(c);
    int range = f.py - f.view.y + SettingsPrinterBodyHeight(&p->printers) + 24;
    if (!valid_navigation(&p->navigation, c, &f) ||
        !valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f.view.y, UI_SB_W, f.view.h)))
        return false;

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "Printers", UI_TEXT);
    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        SettingsPaintPrinters(&p->printers, c.x + f.px, c.y + f.py - p->content_pos, f.pw);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}

#define NET_FIELDS  NOVA_WM_SETTINGS_NETWORK_FIELDS
#define NET_CHIP_W  168
#define NET_BOX_W   200
static const char *const g_net_labels[NET_FIELDS] = {
    "IP address", "Subnet mask", "Gateway", "Preferred DNS", "Alternate DNS"
};
GdiRect SettingsNetworkEdit(int x, int y, int w) { return RECT(x + w - 16 - 96, y + 20, 96, 32); }
GdiRect SettingsNetworkChip(int x, int y, int i) { return RECT(x + i * (NET_CHIP_W + SETTINGS_DISPLAY_CHIP_GAP), y + 88 + 26, NET_CHIP_W, SETTINGS_DISPLAY_CHIP_H); }
/* field @f's row (manual: all five; automatic: the two DNS servers only) */
bool SettingsNetworkFieldShown(bool manual, int f) { return manual || f >= 3; }
static int net_row_y(bool manual, int y, int f)
{
    int r = 0;
    for (int i = 0; i < f; i++) r += SettingsNetworkFieldShown(manual, i);
    return y + 88 + 26 + SETTINGS_DISPLAY_CHIP_H + 16 + r * 50;
}
GdiRect SettingsNetworkBox(bool manual, int x, int y, int w, int f)
{
    return RECT(x + w - 16 - NET_BOX_W, net_row_y(manual, y, f) + 6, NET_BOX_W, 32);
}
static int net_end_y(bool manual, int y) { return net_row_y(manual, y, NET_FIELDS); }
GdiRect SettingsNetworkSave(bool manual, int x, int y)   { return RECT(x, net_end_y(manual, y) + 28, 100, 32); }
GdiRect SettingsNetworkCancel(bool manual, int x, int y) { return RECT(x + 112, net_end_y(manual, y) + 28, 100, 32); }

const char *SettingsNetworkFieldLabel(int field) { return g_net_labels[field]; }

static int net_form(const NovaWmSettingsNetworkInfo *p, int x, int y, int w)
{
    GdiTextBold(x, y + 88, "IP assignment", UI_TEXT);
    for (int i = 0; i < 2; i++) {
        GdiRect r = SettingsNetworkChip(x, y, i);
        bool on = p->manual == (i == 1);
        GdiRoundRect(r, 6, on ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
        GdiTextCenter(r.x, r.y + 8, r.w, i ? "Manual" : "Automatic (DHCP)", on ? GDI_WHITE : UI_TEXT);
    }
    for (int f = 0; f < NET_FIELDS; f++) {
        if (!SettingsNetworkFieldShown(p->manual, f)) continue;
        int ry = net_row_y(p->manual, y, f);
        GdiRoundRect(RECT(x, ry, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
        GdiTextT(x + 16, ry + 14, g_net_labels[f], UI_TEXT);
        GdiRect b = SettingsNetworkBox(p->manual, x, y, w, f);
        GdiRoundRect(b, 6, UI_BG, GDI_TRANSPARENT);
        GdiRoundBorderAlpha(b, 6, f == (int)p->focus ? UI_ACCENT : GDI_WHITE, f == (int)p->focus ? 200 : 30);
        GdiTextT(b.x + 10, b.y + (b.h - GDI_FONT_H) / 2, p->fields[f], UI_TEXT);
        if (f == (int)p->focus)                                            /* the caret */
            GdiFillRect(RECT(b.x + 10 + GdiTextW(p->fields[f]) + 1, b.y + 7, 2, b.h - 14), UI_ACCENT);
    }
    int ey = net_end_y(p->manual, y);
    GdiTextT(x, ey, p->manual ? "Leave the DNS servers blank for none." :
                                     "Leave the DNS servers blank to get them from DHCP.", UI_TEXT2);
    UiPaintButton(SettingsNetworkSave(p->manual, x, y), "Save", true);
    UiPaintButton(SettingsNetworkCancel(p->manual, x, y), "Cancel", false);
    if (p->error[0]) GdiTextT(x + 228, ey + 36, p->error, GDI_C(0xE0, 0x60, 0x60));
    return ey + 28 + 32;
}


int SettingsNetworkBodyHeight(const NovaWmSettingsNetworkInfo *p)
{
    if (p->state == NOVA_WM_NET_ABSENT) return 88 + GDI_FONT_H;
    if (p->editing) return net_end_y(p->manual, 0) + 60;
    return 88 + (int)p->count * 50 - 6;
}

int SettingsPaintNetwork(const NovaWmSettingsNetworkInfo *p, int x, int y, int w)
{
    static const char *const states[] = {
        "No network adapter found", "Disconnected (no link)", "Connecting (waiting for DHCP)...",
        "Connected (IPv6, DHCPv6)", "Connected",
    };
    static const GdiColor dots[] = { GDI_C(0xD0, 0x40, 0x40), GDI_C(0xE8, 0xA8, 0x20), GDI_C(0x2E, 0xB8, 0x5C) };
    GdiRoundRect(RECT(x, y, w, 72), 8, UI_CARD, GDI_TRANSPARENT);
    GdiTextBold(x + 16, y + 14, "Ethernet", UI_TEXT);
    GdiRoundRect(RECT(x + 16, y + 44, 10, 10), 5, dots[p->dot], GDI_TRANSPARENT);
    GdiTextT(x + 34, y + 40, states[p->state], UI_TEXT2);
    if (p->state == NOVA_WM_NET_ABSENT) {
        GdiTextT(x, y + 88, "Plug in a network cable, or add a network adapter (Device Manager lists the ones found).",
                 UI_TEXT2);
    } else if (p->editing) {
        return net_form(p, x, y, w);
    } else {
        UiPaintButton(SettingsNetworkEdit(x, y, w), "Edit", false);
        for (unsigned i = 0; i < p->count; ++i)
            SettingsPaintValueRow(x, y + 88 + (int)i * 50, w, p->rows[i].label, p->rows[i].value);
    }
    return y + SettingsNetworkBodyHeight(p);
}

bool SettingsPaintNetworkSnapshot(const NovaWmSettingsNetworkPaint *p, uint64_t generation, GdiRect c)
{
    if (!p || !generation || p->generation != generation || !SettingsClientPaintFits(c) ||
        p->width != c.w || p->height != c.h ||
        (p->scale != 1 && p->scale != 2) || p->scale != (uint32_t)GdiScale() ||
        p->content_pos < 0 || p->content_pos > 32768 || p->network.state > NOVA_WM_NET_READY ||
        p->network.count > NOVA_WM_SETTINGS_NETWORK_ROWS || p->network.dot > 2 ||
        p->network.editing > 1 || p->network.manual > 1 || p->network.focus >= NOVA_WM_SETTINGS_NETWORK_FIELDS ||
        !terminated(p->network.error, sizeof(p->network.error)))
        return false;
    for (unsigned i = 0; i < NOVA_WM_SETTINGS_NETWORK_FIELDS; ++i)
        if (!terminated(p->network.fields[i], sizeof(p->network.fields[i]))) return false;
    for (unsigned i = 0; i < p->network.count; ++i)
        if (!terminated(p->network.rows[i].label, sizeof(p->network.rows[i].label)) ||
            !terminated(p->network.rows[i].value, sizeof(p->network.rows[i].value))) return false;

    SettingsFrame f = SettingsFrameOf(c);
    int range = f.py - f.view.y + SettingsNetworkBodyHeight(&p->network) + 24;
    if (!valid_navigation(&p->navigation, c, &f) ||
        !valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f.view.y, UI_SB_W, f.view.h))) return false;

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "Network", UI_TEXT);
    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        SettingsPaintNetwork(&p->network, c.x + f.px, c.y + f.py - p->content_pos, f.pw);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}

GdiRect SettingsAppsUninstallButton(int x, int y, int w, int row)
{
    return RECT(x + w - 16 - 104, y + row * SETTINGS_APPS_ROW_H + 14, 104, 32);
}

GdiRect SettingsAppsCancelButton(int x, int y, int w, int row)
{
    return RECT(x + w - 16 - 104 - 10 - 88, y + row * SETTINGS_APPS_ROW_H + 14, 88, 32);
}

static int apps_note_y(unsigned total)
{
    return SETTINGS_APPS_INTRO_H + (total ? (int)total * SETTINGS_APPS_ROW_H : SETTINGS_APPS_NOTE_H);
}

int SettingsAppsBodyHeight(unsigned total, bool note)
{
    return apps_note_y(total) + (note ? SETTINGS_APPS_NOTE_H : 0);
}

void SettingsAppsVisibleRows(unsigned total, int top, int bottom, UINT32 *first, UINT32 *count)
{
    unsigned begin = 0;
    for (; begin < total; ++begin)
        if (SETTINGS_APPS_INTRO_H + (int)(begin + 1) * SETTINGS_APPS_ROW_H - 8 > top) break;
    unsigned end = begin;
    for (; end < total; ++end)
        if (SETTINGS_APPS_INTRO_H + (int)end * SETTINGS_APPS_ROW_H >= bottom) break;
    *first = begin;
    *count = end - begin;
}

bool SettingsAppsNoteVisible(unsigned total, int top, int bottom)
{
    int y = apps_note_y(total);
    return y < bottom && y + SETTINGS_APPS_NOTE_H > top;
}

void SettingsPaintAppsIntro(int x, int y)
{
    GdiTextT(x, y, "Apps installed from app packages (.msix, .appx) for this account.", UI_TEXT2);
}

void SettingsPaintAppsRow(const NovaWmSettingsAppsRow *row, int x, int y, int w, int index,
                          void (*icon)(void *, int, int), void *context)
{
    int ry = y + index * SETTINGS_APPS_ROW_H;
    GdiRoundRect(RECT(x, ry, w, SETTINGS_APPS_ROW_H - 8), 8,
                 row->flags & NOVA_WM_SETTINGS_APP_SELECTED ? UI_HOVER : UI_CARD, GDI_TRANSPARENT);
    icon(context, x + 14, ry + 12);
    GdiTextBold(x + 58, ry + 10, row->name, UI_TEXT);
    bool confirm = !!(row->flags & NOVA_WM_SETTINGS_APP_CONFIRM);
    GdiTextT(x + 58, ry + 32, confirm ? "This app and its info will be uninstalled." : row->detail, UI_TEXT2);
    if (row->flags & NOVA_WM_SETTINGS_APP_RUNNING) return;
    if (confirm) UiPaintButton(SettingsAppsCancelButton(x, y, w, index), "Cancel", false);
    UiPaintButton(SettingsAppsUninstallButton(x, y, w, index), "Uninstall", confirm);
}

int SettingsPaintAppsFooter(unsigned total, const char *note, int x, int y)
{
    int bottom = y + apps_note_y(total);
    if (!total) GdiTextT(x, y + SETTINGS_APPS_INTRO_H + 8, "No apps are installed from packages.", UI_TEXT2);
    if (note[0]) {
        GdiTextT(x, bottom + 8, note, UI_TEXT2);
        bottom += SETTINGS_APPS_NOTE_H;
    }
    return bottom;
}

size_t SettingsAppsAssetBytes(const NovaWmSettingsAppsPaint *p, unsigned slot)
{
    if (!p || (p->scale != 1 && p->scale != 2) ||
        slot >= p->apps.count || slot >= NOVA_WM_SETTINGS_APPS_MAX_ROWS ||
        p->apps.rows[slot].icon.kind != NOVA_WM_ICON_ARGB)
        return 0;
    size_t side = NOVA_WM_SETTINGS_APPS_ICON_SIDE * p->scale;
    return side * side * sizeof(UINT32);
}

static bool valid_apps_icon(const NovaWmIconPaint *icon)
{
    if (icon->kind > NOVA_WM_ICON_PC) return false;
    if (icon->kind == NOVA_WM_ICON_FOLDER) return icon->app_id <= FOLDER_PROJECTS;
    if (icon->kind == NOVA_WM_ICON_APP && icon->app_id >= APP_COUNT) return false;
    return terminated(icon->label, sizeof(icon->label));
}

static bool valid_apps_snapshot(const NovaWmSettingsAppsPaint *p, uint64_t gen, GdiRect c,
                                const SettingsFrame *f)
{
    if (!p || !gen || p->generation != gen || p->width != c.w || p->height != c.h ||
        (p->scale != 1 && p->scale != 2) || p->scale != (uint32_t)GdiScale() ||
        p->content_pos < 0 || p->content_pos > 32768 ||
        p->apps.total > NOVA_WM_SETTINGS_APPS_MAX_ROWS || p->apps.note_present > 1 ||
        !terminated(p->apps.note, sizeof(p->apps.note)))
        return false;
    const NovaWmSettingsAppsBody *apps = &p->apps;
    int top = f->view.y - f->py + p->content_pos, bottom = top + f->view.h;
    UINT32 first, count;
    SettingsAppsVisibleRows(apps->total, top, bottom, &first, &count);
    bool note_visible = apps->note_present && SettingsAppsNoteVisible(apps->total, top, bottom);
    if (apps->first != first || apps->count != count || note_visible != (apps->note[0] != '\0')) return false;
    for (unsigned i = 0; i < count; ++i) {
        const NovaWmSettingsAppsRow *r = &apps->rows[i];
        if ((r->flags & ~(NOVA_WM_SETTINGS_APP_SELECTED | NOVA_WM_SETTINGS_APP_CONFIRM |
                          NOVA_WM_SETTINGS_APP_RUNNING)) || !valid_apps_icon(&r->icon) ||
            !terminated(r->name, sizeof(r->name)) || !terminated(r->detail, sizeof(r->detail)))
            return false;
    }
    int range = f->py - f->view.y + SettingsAppsBodyHeight(apps->total, apps->note_present) + 24;
    return valid_navigation(&p->navigation, c, f) &&
           valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f->view.y, UI_SB_W, f->view.h));
}

typedef struct {
    const NovaWmIconPaint *icon;
    const UINT32 *pixels;
} AppsSnapshotIcon;

static void paint_apps_icon(void *context, int x, int y)
{
    const AppsSnapshotIcon *asset = context;
    if (asset->icon->kind == NOVA_WM_ICON_NONE) AppDrawGlyph(GL_WINDOWS, x + 4, y + 4, 24, UI_TEXT2);
    else AppPaintIcon(asset->icon, asset->pixels, x, y, NOVA_WM_SETTINGS_APPS_ICON_SIDE);
}

bool SettingsPaintAppsSnapshot(const NovaWmSettingsAppsPaint *p, uint64_t generation, GdiRect c,
                               const UINT32 *(*pixels)(void *, unsigned), void *context)
{
    if (!SettingsClientPaintFits(c)) return false;
    SettingsFrame f = SettingsFrameOf(c);
    if (!valid_apps_snapshot(p, generation, c, &f)) return false;

    const UINT32 *images[NOVA_WM_SETTINGS_APPS_MAX_ROWS] = {0};
    for (unsigned i = 0; i < p->apps.count; ++i)
        if (SettingsAppsAssetBytes(p, i) && (!pixels || !(images[i] = pixels(context, i)))) return false;

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "Apps", UI_TEXT);
    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        int x = c.x + f.px, y = c.y + f.py - p->content_pos;
        SettingsPaintAppsIntro(x, y);
        for (unsigned i = 0; i < p->apps.count; ++i) {
            const NovaWmSettingsAppsRow *r = &p->apps.rows[i];
            AppsSnapshotIcon icon = {&r->icon, images[i]};
            SettingsPaintAppsRow(r, x, y + SETTINGS_APPS_INTRO_H, f.pw, (int)(p->apps.first + i),
                                paint_apps_icon, &icon);
        }
        SettingsPaintAppsFooter(p->apps.total, p->apps.note, x, y);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}

enum { BLUETOOTH_CARD_H = 72, BLUETOOTH_HEAD_GAP = 16, BLUETOOTH_TITLE_H = 28 };

GdiRect SettingsBluetoothAdd(int x, int y, int w)
{
    return RECT(x + w - 16 - 120, y + 20, 120, 32);
}

GdiRect SettingsBluetoothButton(int x, int y, int w)
{
    return RECT(x + w - 16 - 136, y, 136, 32);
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
    GdiRoundRect(RECT(x, y, w, SETTINGS_BLUETOOTH_ROW_H - 8), 8,
                 r->flags & NOVA_WM_BLUETOOTH_ROW_SELECTED ? UI_HOVER : UI_CARD, GDI_TRANSPARENT);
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
    GdiRoundRect(RECT(x, y, w, BLUETOOTH_CARD_H), 8, UI_CARD, GDI_TRANSPARENT);
    AppDrawGlyph(GL_BLUETOOTH, x + 14, y + 14, 22, radio ? UI_ACCENT : UI_TEXT3);
    GdiTextBold(x + 46, y + 14, "Bluetooth", UI_TEXT);
    GdiRoundRect(RECT(x + 46, y + 44, 10, 10), 5,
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

static bool valid_bluetooth(const NovaWmSettingsBluetoothInfo *p)
{
    if (p->flags & ~(NOVA_WM_BLUETOOTH_RADIO | NOVA_WM_BLUETOOTH_SCANNED | NOVA_WM_BLUETOOTH_SEARCHING) ||
        p->count > NOVA_WM_SETTINGS_BLUETOOTH_MAX_ROWS || p->paired > p->count || p->reserved ||
        !terminated(p->state, sizeof(p->state)) || !terminated(p->note, sizeof(p->note)))
        return false;
    for (unsigned i = 0; i < p->count; ++i) {
        const NovaWmSettingsBluetoothRow *r = &p->rows[i];
        if ((r->flags & ~(NOVA_WM_BLUETOOTH_ROW_SELECTED | NOVA_WM_BLUETOOTH_ROW_CONNECTED)) ||
            r->button > NOVA_WM_BLUETOOTH_BUTTON_REMOVE || !terminated(r->name, sizeof(r->name)) ||
            !terminated(r->detail, sizeof(r->detail)))
            return false;
    }
    return true;
}

bool SettingsPaintBluetoothSnapshot(const NovaWmSettingsBluetoothPaint *p, uint64_t generation, GdiRect c)
{
    if (!p || !generation || p->generation != generation || !SettingsClientPaintFits(c) ||
        p->width != c.w || p->height != c.h || (p->scale != 1 && p->scale != 2) ||
        p->scale != (uint32_t)GdiScale() || p->content_pos < 0 || p->content_pos > 32768 ||
        !valid_bluetooth(&p->bluetooth))
        return false;

    SettingsFrame f = SettingsFrameOf(c);
    int range = f.py - f.view.y + SettingsBluetoothBodyHeight(&p->bluetooth) + 24;
    if (!valid_navigation(&p->navigation, c, &f) ||
        !valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f.view.y, UI_SB_W, f.view.h)))
        return false;

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "Bluetooth", UI_TEXT);
    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        SettingsPaintBluetooth(&p->bluetooth, c.x + f.px, c.y + f.py - p->content_pos, f.pw);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}

#define PROF_H 48
#define RULE_H 40
#define NET_CARD_H 92

/* A Windows 11 toggle switch, 40 x 20 */
static void toggle(int x, int y, bool on)
{
    if (on) GdiRoundRect(RECT(x, y, 40, 20), 10, UI_ACCENT, GDI_TRANSPARENT);
    else {
        GdiRoundRect(RECT(x, y, 40, 20), 10, UI_BG, GDI_TRANSPARENT);
        GdiRoundBorderAlpha(RECT(x, y, 40, 20), 10, UI_TEXT2, 255);
    }
    GdiFillCircle(on ? x + 30 : x + 10, y + 10, on ? 6 : 5, on ? GDI_C(0, 0, 0) : UI_TEXT2);
}

/* The page's parts (the painter and the mouse use the same numbers) */
GdiRect SettingsFirewallCategory(int px, int py, int pw, int i)        /* 0 Public, 1 Private */
{
    return RECT(px + pw - 16 - (2 - i) * 104, py + 46, 96, 30);
}
static int prof_y(int py, int i) { return py + NET_CARD_H + 32 + i * (PROF_H + 6); }
GdiRect SettingsFirewallProfileToggle(int px, int py, int pw, int i) { return RECT(px + pw - 16 - 40, prof_y(py, i) + 14, 40, 20); }
static int rules_y(int py) { return prof_y(py, 3) + 34; }
GdiRect SettingsFirewallRuleToggle(int px, int py, int pw, int i) { return RECT(px + pw - 16 - 40, rules_y(py) + i * (RULE_H + 4) + 10, 40, 20); }
GdiRect SettingsFirewallRestore(int px, int py, int pw) { return RECT(px + pw - 150, rules_y(py) - 34, 150, 28); }

static const char *const g_prof_names[3] = { "Domain network", "Private network", "Public network" };


int SettingsFirewallBodyHeight(const NovaWmSettingsFirewallInfo *p)
{
    return rules_y(0) + (int)p->count * (RULE_H + 4) + 4 +
           (p->footer[0] ? 22 : 0) + (p->note[0] ? 22 : 0);
}

int SettingsPaintFirewall(const NovaWmSettingsFirewallInfo *p, int x, int y, int w)
{
    static const char *const network_state[] = { "Public network", "Private network", "Domain network" };
    GdiRoundRect(RECT(x, y, w, NET_CARD_H), 8, UI_CARD, GDI_TRANSPARENT);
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

    GdiTextBold(x, y + NET_CARD_H + 8, "Firewall", UI_TEXT);
    for (int i = 0; i < 3; ++i) {
        int ry = prof_y(y, i);
        uint32_t flags = p->profile[i];
        bool enabled = flags & NOVA_WM_FIREWALL_ENABLED;
        GdiRoundRect(RECT(x, ry, w, PROF_H), 8, UI_CARD, GDI_TRANSPARENT);
        GdiTextT(x + 16, ry + 6, g_prof_names[i], UI_TEXT);
        if (p->active_profiles & (1u << i))
            GdiTextT(x + 16 + GdiTextW(g_prof_names[i]), ry + 6, "  (active)", UI_TEXT);
        const char *state = !enabled ? "Off: this PC is not protected on these networks" :
                            flags & NOVA_WM_FIREWALL_BLOCK_ALL ? "On, blocking all incoming connections" :
                            flags & NOVA_WM_FIREWALL_DEFAULT_IN ? "On, incoming connections allowed" :
                            "On, incoming connections blocked unless a rule allows them";
        GdiTextT(x + 16, ry + 26, state, enabled ? UI_TEXT2 : GDI_C(0xE8, 0xA8, 0x20));
        GdiRect t = SettingsFirewallProfileToggle(x, y, w, i);
        toggle(t.x, t.y, enabled);
    }

    int ry = rules_y(y);
    GdiTextBold(x, ry - 28, p->header, UI_TEXT);
    UiPaintButton(SettingsFirewallRestore(x, y, w), "Restore defaults", false);
    for (unsigned i = 0; i < p->count; ++i) {
        const NovaWmSettingsFirewallRule *row = &p->rules[i];
        int yy = ry + (int)i * (RULE_H + 4);
        GdiRoundRect(RECT(x, yy, w, RULE_H), 6, UI_CARD, GDI_TRANSPARENT);
        GdiTextT(x + 16, yy + 2, row->name, row->enabled ? UI_TEXT : UI_TEXT3);
        GdiTextT(x + 16, yy + 20, row->detail, UI_TEXT3);
        GdiRect t = SettingsFirewallRuleToggle(x, y, w, (int)i);
        toggle(t.x, t.y, row->enabled != 0);
    }
    int ny = ry + (int)p->count * (RULE_H + 4) + 4;
    if (p->footer[0]) { GdiTextT(x + 16, ny, p->footer, UI_TEXT2); ny += 22; }
    if (p->note[0]) GdiTextT(x, ny, p->note, GDI_C(0xE0, 0x60, 0x60));
    return y + SettingsFirewallBodyHeight(p);
}

bool SettingsPaintFirewallSnapshot(const NovaWmSettingsFirewallPaint *p, uint64_t generation, GdiRect c)
{
    if (!p || !generation || p->generation != generation || !SettingsClientPaintFits(c) ||
        p->width != c.w || p->height != c.h ||
        (p->scale != 1 && p->scale != 2) || p->scale != (uint32_t)GdiScale() ||
        p->content_pos < 0 || p->content_pos > 32768 || p->firewall.connected > 1 ||
        p->firewall.category > 2 || p->firewall.active_profiles > 7 ||
        p->firewall.count > NOVA_WM_SETTINGS_FIREWALL_RULES || !terminated(p->firewall.network, sizeof(p->firewall.network)) ||
        !terminated(p->firewall.header, sizeof(p->firewall.header)) || !terminated(p->firewall.footer, sizeof(p->firewall.footer)) ||
        !terminated(p->firewall.note, sizeof(p->firewall.note)))
        return false;
    for (unsigned i = 0; i < 3; ++i)
        if (p->firewall.profile[i] & ~(NOVA_WM_FIREWALL_ENABLED | NOVA_WM_FIREWALL_BLOCK_ALL | NOVA_WM_FIREWALL_DEFAULT_IN))
            return false;
    for (unsigned i = 0; i < p->firewall.count; ++i) {
        const NovaWmSettingsFirewallRule *row = &p->firewall.rules[i];
        if (row->enabled > 1 || !terminated(row->name, sizeof(row->name)) ||
            !terminated(row->detail, sizeof(row->detail))) return false;
    }

    SettingsFrame f = SettingsFrameOf(c);
    int range = f.py - f.view.y + SettingsFirewallBodyHeight(&p->firewall) + 24;
    if (!valid_navigation(&p->navigation, c, &f) ||
        !valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f.view.y, UI_SB_W, f.view.h))) return false;

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "Firewall", UI_TEXT);
    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        SettingsPaintFirewall(&p->firewall, c.x + f.px, c.y + f.py - p->content_pos, f.pw);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}

GdiRect SettingsWifiRefresh(int x, int y, int w)
{
    return RECT(x + w - 16 - 96, y + 20, 96, 32);
}

GdiRect SettingsWifiDisconnect(int x, int y, int w)
{
    return RECT(x + w - 16 - 96 - 12 - 120, y + 20, 120, 32);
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
    return RECT(x + 16, row_y + SETTINGS_WIFI_ROW_H - 4, w - 32 - 112, 32);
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
    return RECT(x + w - 16 - 100, r.y, 100, 32);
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
        GdiFillRect(RECT(x + i * 6, y + 18 - h, 4, h), on ? UI_TEXT : UI_LINE);
    }
}

static void paint_wifi_field(GdiRect r, const char *text, const char *hint, bool focus)
{
    GdiRoundRect(r, 6, UI_BG, GDI_TRANSPARENT);
    GdiRoundBorderAlpha(r, 6, UI_ACCENT, focus ? 200 : 80);
    GdiTextT(r.x + 10, r.y + (r.h - GDI_FONT_H) / 2, text[0] ? text : hint, text[0] ? UI_TEXT : UI_TEXT2);
    if (focus) GdiFillRect(RECT(r.x + 10 + GdiTextW(text) + 1, r.y + 7, 2, r.h - 14), UI_ACCENT);
}

int SettingsPaintWifi(const NovaWmSettingsWifiInfo *p, int x, int y, int w)
{
    bool have = p->flags & NOVA_WM_WIFI_HAVE, connected = p->flags & NOVA_WM_WIFI_CONNECTED;
    GdiRoundRect(RECT(x, y, w, 72), 8, UI_CARD, GDI_TRANSPARENT);
    GdiTextBold(x + 16, y + 14, p->adapter, UI_TEXT);
    GdiColor dot = !have ? GDI_C(0xD0, 0x40, 0x40) : connected ? GDI_C(0x2E, 0xB8, 0x5C) : GDI_C(0xE8, 0xA8, 0x20);
    GdiRoundRect(RECT(x + 16, y + 44, 10, 10), 5, dot, GDI_TRANSPARENT);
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
        GdiRoundRect(RECT(x, ry, w, row_h), 8, selected ? UI_HOVER : UI_CARD, GDI_TRANSPARENT);
        paint_wifi_bars(x + 16, ry + 12, r->quality);
        GdiTextBold(x + 52, ry + 6, r->name, UI_TEXT);
        GdiTextT(x + 52, ry + 26, r->detail, UI_TEXT2);
        if (!selected || (r->flags & NOVA_WM_WIFI_ROW_CONNECTED)) continue;
        if (enterprise) paint_wifi_field(SettingsWifiUser(x, ry, w), p->user, "User name", user_focus);
        if (r->flags & NOVA_WM_WIFI_ROW_SECURE) {
            char dots[64];
            unsigned n = p->masked_length;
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

static bool valid_wifi(const NovaWmSettingsWifiInfo *p)
{
    if (p->flags & ~(NOVA_WM_WIFI_HAVE | NOVA_WM_WIFI_CONNECTED | NOVA_WM_WIFI_SCANNED |
                     NOVA_WM_WIFI_USER_FOCUS | NOVA_WM_WIFI_CERTIFICATE) ||
        p->count > NOVA_WM_SETTINGS_WIFI_MAX_ROWS || p->selected < -1 || p->selected >= (int)p->count ||
        p->masked_length >= 64 ||
        !terminated(p->adapter, sizeof(p->adapter)) || !terminated(p->state, sizeof(p->state)) ||
        !terminated(p->user, sizeof(p->user)) || !terminated(p->note, sizeof(p->note)) ||
        !terminated(p->more, sizeof(p->more)))
        return false;
    for (unsigned i = 0; i < p->count; ++i) {
        const NovaWmSettingsWifiRow *r = &p->rows[i];
        if ((r->flags & ~(NOVA_WM_WIFI_ROW_SECURE | NOVA_WM_WIFI_ROW_ENTERPRISE | NOVA_WM_WIFI_ROW_CONNECTED)) ||
            !terminated(r->name, sizeof(r->name)) || !terminated(r->detail, sizeof(r->detail)))
            return false;
    }
    return true;
}

bool SettingsPaintWifiSnapshot(const NovaWmSettingsWifiPaint *p, uint64_t generation, GdiRect c)
{
    if (!p || !generation || p->generation != generation || !SettingsClientPaintFits(c) ||
        p->width != c.w || p->height != c.h || (p->scale != 1 && p->scale != 2) ||
        p->scale != (uint32_t)GdiScale() || p->content_pos < 0 || p->content_pos > 32768 || !valid_wifi(&p->wifi))
        return false;
    SettingsFrame f = SettingsFrameOf(c);
    int body_range = f.py - f.view.y + SettingsWifiBodyHeight(&p->wifi) + 24;
    if (!valid_navigation(&p->navigation, c, &f) ||
        !valid_bar(&p->content_bar, body_range, RECT(c.w - UI_SB_W, f.view.y, UI_SB_W, f.view.h)))
        return false;

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "Wi-Fi", UI_TEXT);
    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        SettingsPaintWifi(&p->wifi, c.x + f.px, c.y + f.py - p->content_pos, f.pw);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}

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
    return RECT(x + (int)(index % cols) * 100, y + 52 + (int)(index / cols) * 100, 88, 88);
}

GdiRect SettingsAccountsImageRect(const NovaWmSettingsAccountsInfo *p, unsigned slot, int x, int y, int width)
{
    if (p->page == NOVA_WM_ACCOUNTS_PICTURES) return picture_tile(slot + 1, x, y, width);
    if (p->page != NOVA_WM_ACCOUNTS_OVERVIEW) return (GdiRect){0};
    if (!slot) return RECT(x + 20, y + 20, 64, 64);
    return RECT(x + 14, y + 118 + (p->note[0] ? 24 : 0) + 26 + 58 + (int)(slot - 1) * 60 + 9, 36, 36);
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
        GdiRect b = RECT(x + (int)i * 176, y, 168, 32);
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
    GdiRect ok = RECT(x, y, width > 100 ? width : 100, 32);
    accounts_button(ok, accept, true, paint, hit, context, SETTINGS_ACCOUNT_OK, 0);
    accounts_button(RECT(x + ok.w + 12, ok.y, 100, 32), "Cancel", false, paint, hit, context,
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
        GdiRect b = RECT(x + w - 276, row + 6, 260, 32);
        if (paint) {
            bool focused = p->focus == i;
            GdiRoundRect(RECT(x, row, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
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
            if (focused) GdiFillRect(RECT(tx + 1, b.y + 7, 2, b.h - 14), UI_ACCENT);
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
    if (!pictures || !pictures[slot]) return false;
    WallpaperPaintCover(r, pictures[slot], width, NOVA_WM_WALLPAPER_THUMB_HEIGHT);
    return true;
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
    accounts_button(RECT(x, bottom - 32, 100, 32), "Cancel", false, paint, hit, context,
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
        GdiRoundRect(RECT(x, y, w, 104), 8, UI_CARD, GDI_TRANSPARENT);
        if (!paint_account_image(RECT(x + 20, y + 20, 64, 64), pictures, 0, source_width))
            accounts_initial(x + 20, y + 20, 64, p->current.initial);
        GdiTextLarge(x + 104, y + 20, p->current.name, UI_TEXT);
        GdiTextT(x + 104, y + 58, p->current.status, UI_TEXT2);
    }
    accounts_button(RECT(x + w - 166, y + 16, 150, 32), p->password ? "Change password" : "Add a password",
                    false, paint, hit, context, SETTINGS_ACCOUNT_PASSWORD, 0);
    accounts_button(RECT(x + w - 166, y + 56, 150, 32), "Change picture", false, paint, hit, context,
                    SETTINGS_ACCOUNT_PICTURE, 0);
    y += 118;
    if (p->note[0]) {
        if (paint) GdiTextT(x, y, p->note, UI_ACCENT);
        y += 24;
    }
    if (paint) {
        GdiTextBold(x, y, "Other users", UI_TEXT);
        GdiRoundRect(RECT(x, y + 26, w, 52), 6, UI_CARD, GDI_TRANSPARENT);
        GdiTextT(x + 16, y + 43, "Add other user", UI_TEXT);
    }
    y += 26;
    if (p->admin)
        accounts_button(RECT(x + w - 146, y + 10, 130, 32), "Add account", true, paint, hit, context,
                        SETTINGS_ACCOUNT_ADD, 0);
    else if (paint) {
        const char *label = "An administrator adds accounts";
        GdiTextT(x + w - 16 - GdiTextW(label), y + 17, label, UI_TEXT3);
    }
    y += 58;
    for (unsigned i = 0; i < p->count; i++, y += 60) {
        const NovaWmSettingsAccountRow *a = &p->others[i];
        if (paint) {
            GdiRoundRect(RECT(x, y, w, 54), 6, UI_CARD, GDI_TRANSPARENT);
            if (!paint_account_image(RECT(x + 14, y + 9, 36, 36), pictures, i + 1, source_width))
                accounts_initial(x + 14, y + 9, 36, a->initial);
            GdiTextT(x + 62, y + 8, a->name, UI_TEXT);
            GdiTextT(x + 62, y + 28, a->status, UI_TEXT2);
        }
        if (p->admin) {
            accounts_button(RECT(x + w - 308, y + 11, 190, 32), "Change account type", false,
                            paint, hit, context, SETTINGS_ACCOUNT_TYPE, i + 1);
            accounts_button(RECT(x + w - 106, y + 11, 90, 32), "Remove", false,
                            paint, hit, context, SETTINGS_ACCOUNT_REMOVE, i + 1);
        }
    }
    if (paint && !p->count) GdiTextT(x, y + 4, "No other accounts on this PC yet.", UI_TEXT2);
    return bottom;
}

static bool valid_account_row(const NovaWmSettingsAccountRow *p)
{
    return p->initial <= UINT8_MAX && p->name[0] && terminated(p->name, sizeof(p->name)) &&
           terminated(p->status, sizeof(p->status));
}

bool SettingsPaintAccountsSnapshot(const NovaWmSettingsAccountsPaint *p, uint64_t generation, GdiRect c,
                                   const UINT32 *const *pictures)
{
    if (!p || !generation || p->generation != generation || p->reserved[0] || p->reserved[1] ||
        !SettingsClientPaintFits(c) ||
        p->width != c.w || p->height != c.h || p->scale != (uint32_t)GdiScale() ||
        (p->scale != 1 && p->scale != 2) || p->content_pos < 0 || p->content_pos > 32768) return false;
    const NovaWmSettingsAccountsInfo *a = &p->accounts;
    if (a->page > NOVA_WM_ACCOUNTS_PICTURES || a->admin > 1 || a->password > 1 ||
        a->count > NOVA_WM_SETTINGS_ACCOUNT_ASSETS || !terminated(a->note, sizeof(a->note))) return false;
    if (a->page == NOVA_WM_ACCOUNTS_OVERVIEW && a->count > NOVA_WM_SETTINGS_ACCOUNT_ROWS) return false;
    unsigned slots = a->page == NOVA_WM_ACCOUNTS_PICTURES ? a->count :
                     a->page == NOVA_WM_ACCOUNTS_OVERVIEW ? a->count + 1 : 0;
    if ((a->images >> slots) || (a->images && !pictures)) return false;
    for (unsigned i = 0; i < slots; i++)
        if ((a->images & (UINT32_C(1) << i)) && !pictures[i]) return false;
    if (a->page == NOVA_WM_ACCOUNTS_PICTURES) {
        if (a->current.initial > UINT8_MAX ||
            (a->picture_selection != UINT32_MAX && a->picture_selection > a->count)) return false;
    } else if (a->page == NOVA_WM_ACCOUNTS_OVERVIEW) {
        if (!valid_account_row(&a->current)) return false;
        for (unsigned i = 0; i < a->count; i++)
            if (!valid_account_row(&a->others[i])) return false;
    } else if (a->page == NOVA_WM_ACCOUNTS_TYPE || a->page == NOVA_WM_ACCOUNTS_REMOVE) {
        if (a->count || a->fields || !a->current.name[0] ||
            !terminated(a->current.name, sizeof(a->current.name)) ||
            !terminated(a->explanation, sizeof(a->explanation))) return false;
    } else {
        if (a->count || a->focus > 2 || !(a->fields & (1u << a->focus)) ||
            (a->fields != 7 && (a->page != NOVA_WM_ACCOUNTS_PASSWORD || a->fields != 6)) ||
            !terminated(a->user_name, sizeof(a->user_name))) return false;
        for (unsigned i = 0; i < 3; i++)
            if (a->dots[i] > NOVA_WM_SETTINGS_PASSWORD_DOTS) return false;
    }
    SettingsFrame f = SettingsFrameOf(c);
    int range = f.py - f.view.y + SettingsAccountsBodyHeight(a, f.pw) + 24;
    if (!valid_navigation(&p->navigation, c, &f) ||
        !valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f.view.y, UI_SB_W, f.view.h))) return false;
    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "Accounts", UI_TEXT);
    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        SettingsAccountsBody(a, c.x + f.px, c.y + f.py - p->content_pos, f.pw, true, NULL, NULL, pictures, NOVA_WM_WALLPAPER_THUMB_HEIGHT);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}

enum { ICON_SET_CARD_H = 76, ICON_SET_CARD_STEP = ICON_SET_CARD_H + 10, ICON_SET_HEAD_H = 26 };

GdiRect SettingsIconsCardRect(int x, int y, int w, unsigned index)
{
    return RECT(x, y + ICON_SET_HEAD_H + (int)index * ICON_SET_CARD_STEP, w, ICON_SET_CARD_H);
}

GdiRect SettingsIconsPreviewRect(GdiRect card, unsigned index)
{
    return RECT(card.x + 160 + (int)index * 56, card.y + 14,
                NOVA_WM_SETTINGS_ICONS_SIDE, NOVA_WM_SETTINGS_ICONS_SIDE);
}

int SettingsIconsAddY(int y, unsigned sets)
{
    return y + ICON_SET_HEAD_H + (int)sets * ICON_SET_CARD_STEP + 12 + ICON_SET_HEAD_H;
}

int SettingsIconsBodyHeight(unsigned sets, unsigned candidates)
{
    return SETTINGS_DISPLAY_CHIP_H + 16 + SettingsIconsAddY(0, sets) +
           (candidates ? (int)candidates * SETTINGS_BACKGROUND_ADD_ROW_H : 46);
}

void SettingsPaintIconsHeader(int x, int y)
{
    GdiTextBold(x, y, "Icon set", UI_TEXT);
    GdiTextT(x + 80, y, "Apps, folders and files  -  C:\\Windows\\Web\\Icons", UI_TEXT2);
}

void SettingsPaintIconsCard(GdiRect r, const char *name, bool active)
{
    SettingsPaintPersonalizationCard(r, active);
    GdiTextBold(r.x + 16, r.y + 12, name, UI_TEXT);
    if (active) GdiTextT(r.x + 16, r.y + 36, "Active", UI_ACCENT);
}

void SettingsPaintIconsAddHeading(int x, int y, bool empty)
{
    GdiTextBold(x, y - ICON_SET_HEAD_H, "Add an icon set", UI_TEXT);
    if (!empty) return;
    GdiTextT(x, y, "Save a folder of icons (terminal.ico, folder.ico, this-pc.ico, ...) in Downloads,", UI_TEXT2);
    GdiTextT(x, y + 20, "Documents, Desktop or Pictures to add it here.  docs/design/brand lists the names.", UI_TEXT2);
}

size_t SettingsIconsAssetBytes(const NovaWmSettingsIconsPaint *p, unsigned slot)
{
    if (!p || slot >= NOVA_WM_SETTINGS_ICONS_MAX_ASSETS || (p->scale != 1 && p->scale != 2)) return 0;
    unsigned set = slot / NOVA_WM_SETTINGS_ICONS_PREVIEWS, preview = slot % NOVA_WM_SETTINGS_ICONS_PREVIEWS;
    if (set >= p->sets || p->set[set].preview[preview].kind != NOVA_WM_ICON_ARGB) return 0;
    return p->scale == 2 ? NOVA_WM_SETTINGS_ICONS_MAX_BYTES : NOVA_WM_SETTINGS_ICONS_MAX_BYTES / 4;
}

static bool valid_icons(const NovaWmSettingsIconsPaint *p)
{
    if (!p->sets || p->sets > NOVA_WM_SETTINGS_ICONS_MAX_SETS ||
        p->candidates > NOVA_WM_SETTINGS_ICONS_MAX_CANDIDATES)
        return false;
    for (unsigned i = 0; i < p->sets; ++i) {
        const NovaWmSettingsIconSet *set = &p->set[i];
        if (set->active > 1 || set->reserved || !terminated(set->name, sizeof(set->name))) return false;
        for (unsigned k = 0; k < NOVA_WM_SETTINGS_ICONS_PREVIEWS; ++k) {
            const NovaWmIconPaint *icon = &set->preview[k];
            if (icon->kind == NOVA_WM_ICON_ARGB && i) continue;
            if (icon->kind != NOVA_WM_ICON_APP || icon->app_id >= APP_COUNT ||
                !terminated(icon->label, sizeof(icon->label)))
                return false;
        }
    }
    for (unsigned i = 0; i < p->candidates; ++i) {
        const NovaWmSettingsBackgroundCandidate *c = &p->candidate[i];
        if (!terminated(c->name, sizeof(c->name)) || !terminated(c->folder, sizeof(c->folder)))
            return false;
    }
    return true;
}

bool SettingsPaintIconsSnapshot(const NovaWmSettingsIconsPaint *p, uint64_t generation, GdiRect c,
                                const UINT32 *(*pixels)(void *, unsigned), void *context)
{
    if (!p || !generation || p->generation != generation || !SettingsClientPaintFits(c) ||
        p->width != c.w || p->height != c.h || (p->scale != 1 && p->scale != 2) ||
        p->scale != (uint32_t)GdiScale() || p->content_pos < 0 || p->content_pos > 32768 || !valid_icons(p))
        return false;
    SettingsFrame f = SettingsFrameOf(c);
    int range = f.py - f.view.y + SettingsIconsBodyHeight(p->sets, p->candidates) + 24;
    if (!valid_navigation(&p->navigation, c, &f) ||
        !valid_bar(&p->content_bar, range, RECT(c.w - UI_SB_W, f.view.y, UI_SB_W, f.view.h)))
        return false;

    const UINT32 *assets[NOVA_WM_SETTINGS_ICONS_MAX_ASSETS] = {0};
    for (unsigned i = 0; i < p->sets * NOVA_WM_SETTINGS_ICONS_PREVIEWS; ++i)
        if (SettingsIconsAssetBytes(p, i) && (!pixels || !(assets[i] = pixels(context, i)))) return false;

    GdiRect saved = GdiClipRect(), bounds = intersection(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    GdiSetClip(bounds);
    SettingsPaintSidebar(&p->navigation, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, "Personalization", UI_TEXT);
    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    if (GdiInClip(view)) {
        GdiSetClip(intersection(bounds, view));
        int x = c.x + f.px, y = c.y + f.py - p->content_pos;
        for (unsigned i = 0; i < 2; ++i)
            SettingsPaintPersonalizationTab(SettingsPersonalizationTabRect(x, y, i), i, i == 1);
        y += SETTINGS_DISPLAY_CHIP_H + 16;
        SettingsPaintIconsHeader(x, y);
        for (unsigned i = 0; i < p->sets; ++i) {
            const NovaWmSettingsIconSet *set = &p->set[i];
            GdiRect card = SettingsIconsCardRect(x, y, f.pw, i);
            SettingsPaintIconsCard(card, set->name, set->active);
            for (unsigned k = 0; k < NOVA_WM_SETTINGS_ICONS_PREVIEWS; ++k) {
                GdiRect icon = SettingsIconsPreviewRect(card, k);
                AppPaintIcon(&set->preview[k], assets[i * NOVA_WM_SETTINGS_ICONS_PREVIEWS + k], icon.x, icon.y, icon.w);
            }
        }
        int add_y = SettingsIconsAddY(y, p->sets);
        SettingsPaintIconsAddHeading(x, add_y, !p->candidates);
        for (unsigned i = 0; i < p->candidates; ++i)
            SettingsPaintBackgroundAddRow(x, add_y + (int)i * SETTINGS_BACKGROUND_ADD_ROW_H, f.pw,
                                         p->candidate[i].name, p->candidate[i].folder);
        GdiSetClip(bounds);
    }
    UiPaintScrollbar(&p->content_bar, c);
    GdiSetClip(saved);
    return true;
}
