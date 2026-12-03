/* Draw the ordinary directory-details viewport from a resolved snapshot. */
#include "explorer_view.h"
#include "icon_view.h"
#include "palette.h"
#include "ui_scroll_view.h"
#include "ui_button.h"

void ExplorerPaintCommand(GdiRect r, Glyph glyph, const char *label, bool enabled)
{
    GdiColor fg = enabled ? UI_TEXT : UI_TEXT3;
    if (label) {
        GdiRoundRect(r, 6, UI_CARD, GDI_TRANSPARENT);
        GdiRoundBorderAlpha(r, 6, GDI_WHITE, 18);
        AppDrawGlyph(glyph, r.x + 10, r.y + (r.h - 14) / 2, 14, fg);
        GdiTextT(r.x + 30, r.y + (r.h - GDI_FONT_H) / 2, label, fg);
    } else {
        AppDrawGlyph(glyph, r.x + (r.w - 16) / 2, r.y + (r.h - 16) / 2, 16, fg);
    }
}

int ExplorerCrumbFirst(GdiRect bar, const char *const *labels, int count)
{
    int first = 0;
    for (;;) {
        int width = first ? GdiTextW("...") + CRUMB_CHEVRON : 0;
        for (int i = first; i < count; i++)
            width += GdiTextW(labels[i]) + (i + 1 < count ? CRUMB_CHEVRON : 0);
        if (width <= bar.w - 20 || first >= count - 1) return first;
        first++;
    }
}

int ExplorerCrumbStartX(GdiRect bar, bool ellipsis)
{
    return bar.x + 10 + (ellipsis ? GdiTextW("...") + CRUMB_CHEVRON : 0);
}

void ExplorerPaintPreviewBase(GdiRect pane)
{
    GdiAlphaFill(pane, GDI_C(23, 28, 44), 135);
    GdiAlphaFill(RECT(pane.x, pane.y, 1, pane.h), GDI_WHITE, 30);
    GdiTextBold(pane.x + 16, pane.y + 18, "Preview", UI_TEXT);
}

void ExplorerPaintPreviewHint(GdiRect pane)
{
    int x = pane.x + 16, y = pane.y + 18, width = pane.w - 32;
    AppDrawGlyph(GL_FILE, x + (width - 48) / 2, y + 56, 48, UI_TEXT3);
    GdiTextCenter(x, y + 134, width, "Select an item", UI_TEXT2);
    GdiTextCenter(x, y + 154, width, "to see its details.", UI_TEXT3);
}

GdiRect ExplorerPaintPreviewCard(GdiRect pane)
{
    GdiRect image = RECT(pane.x + 16, pane.y + 52, NOVA_WM_EXPLORER_ITEM_IMAGE_WIDTH,
                         NOVA_WM_EXPLORER_ITEM_IMAGE_HEIGHT);
    GdiRoundAlpha(image, 10, GDI_WHITE, 12);
    return image;
}

static void preview_label(int x, int y, int width, const char *text, bool bold)
{
    char label[NOVA_WM_EXPLORER_NAME_CAP + 4];
    size_t n = 0;
    while (n < NOVA_WM_EXPLORER_NAME_CAP - 1 && text[n]) {
        label[n] = text[n];
        n++;
    }
    label[n] = '\0';
    int (*measure)(const char *) = bold ? GdiTextBoldW : GdiTextW;
    if (measure(label) > width) {
        int ellipsis = GdiTextW("...");
        while (n && measure(label) + ellipsis > width) label[--n] = '\0';
        label[n++] = '.';
        label[n++] = '.';
        label[n++] = '.';
        label[n] = '\0';
    }
    if (bold) GdiTextBold(x, y, label, UI_TEXT);
    else GdiTextT(x, y, label, UI_TEXT2);
}

void ExplorerPaintPreviewDetails(GdiRect pane, GdiRect c, const char *name, const char *type,
                                 const char *size, const char *dimensions)
{
    int x = pane.x + 16, y = pane.y + 18, width = pane.w - 32;
    preview_label(x, y + 174, width, name, true);
    preview_label(x, y + 198, width, type, false);
    GdiTextT(x, y + 220, size, UI_TEXT2);
    if (dimensions && dimensions[0]) GdiTextT(x, y + 242, dimensions, UI_TEXT2);
    UiPaintButton(off(r_preview_open(c), c), "Open", true);
    UiPaintButton(off(r_preview_copy(c), c), "Copy path", false);
}

size_t ExplorerDrivePreviewAssetBytes(const NovaWmExplorerDrivePreview *preview)
{
    if (!preview || (preview->scale != 1 && preview->scale != 2) ||
        preview->icon.kind != NOVA_WM_ICON_ARGB)
        return 0;
    size_t side = NOVA_WM_EXPLORER_DRIVE_ICON_SIDE * preview->scale;
    return side * side * sizeof(UINT32);
}

static GdiRect intersect(GdiRect a, GdiRect b)
{
    int x = a.x > b.x ? a.x : b.x, y = a.y > b.y ? a.y : b.y;
    int right = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    int bottom = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    return RECT(x, y, right > x ? right - x : 0, bottom > y ? bottom - y : 0);
}

static void clip(GdiRect bounds, GdiRect rect)
{
    GdiSetClip(intersect(bounds, rect));
}

static void paint_toolbar(const NovaWmExplorerPaint *p, GdiRect c, GdiRect bounds)
{
    if (p->flags & NOVA_WM_EXPLORER_AURORA) {
        GdiAlphaFill(c, GDI_C(12, 15, 24), 90);
        GdiAlphaFill(RECT(c.x, c.y, c.w, TB_H), GDI_C(23, 28, 44), 160);
    } else {
        GdiFillRect(RECT(c.x, c.y, c.w, TB_H), UI_PANEL);
    }
    GdiFillRect(RECT(c.x, c.y + TB_H - 1, c.w, 1), UI_LINE);
    ExplorerPaintCommand(off(r_back(), c), GL_BACK, NULL, p->flags & NOVA_WM_EXPLORER_BACK);
    bool directory = !(p->flags & NOVA_WM_EXPLORER_THIS_PC);
    ExplorerPaintCommand(off(r_up(), c), GL_UP, NULL, directory);

    GdiRect bar = off(r_crumbs(c), c);
    GdiRoundRect(bar, 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundBorderAlpha(bar, 6, GDI_WHITE, 18);
    clip(bounds, RECT(bar.x + 4, bar.y, bar.w - 8, bar.h));
    int x = bar.x + 10, ty = bar.y + (bar.h - GDI_FONT_H) / 2;
    if (p->flags & NOVA_WM_EXPLORER_ELLIPSIS) {
        GdiTextT(x, ty, "...", UI_TEXT2);
        x += GdiTextW("...");
        AppDrawGlyph(GL_CHEVRON, x + 4, bar.y + (bar.h - 10) / 2, 10, UI_TEXT3);
        x += CRUMB_CHEVRON;
    }
    for (unsigned i = 0; i < p->crumb_count; i++) {
        const char *label = p->crumbs[i];
        GdiTextT(x, ty, label, i + 1 == p->crumb_count ? UI_TEXT : UI_TEXT2);
        x += GdiTextW(label);
        if (i + 1 < p->crumb_count) {
            AppDrawGlyph(GL_CHEVRON, x + 4, bar.y + (bar.h - 10) / 2, 10, UI_TEXT3);
            x += CRUMB_CHEVRON;
        }
    }
    GdiSetClip(bounds);
    ExplorerPaintCommand(off(r_copy(c), c), GL_FILE, "Copy", p->flags & NOVA_WM_EXPLORER_COPY);
    ExplorerPaintCommand(off(r_paste(c), c), GL_FILE, "Paste", p->flags & NOVA_WM_EXPLORER_PASTE);
    ExplorerPaintCommand(off(r_newdir(c), c), GL_PLUS, "Folder", directory);
    ExplorerPaintCommand(off(r_newfile(c), c), GL_PLUS, "File", directory);
}

static void paint_sidebar(const NovaWmExplorerPaint *p, GdiRect c, GdiRect bounds)
{
    const NovaWmScrollPaint *bar = &p->bars[NOVA_WM_EXPLORER_SIDEBAR];
    GdiRect sv = off(r_side(c), c);
    int sw = SIDE_W - (bar->max > bar->page ? UI_SB_W : 0);
    GdiRect fill = RECT(c.x, c.y + TB_H, SIDE_W, c.h - TB_H);
    if (p->flags & NOVA_WM_EXPLORER_AURORA) GdiAlphaFill(fill, GDI_C(13, 17, 30), 150);
    else GdiFillRect(fill, UI_PANEL);
    GdiFillRect(RECT(c.x + SIDE_W - 1, c.y + TB_H, 1, c.h - TB_H), UI_LINE);
    clip(bounds, sv);
    int sy = sv.y - bar->pos;
    for (unsigned i = 0; i < p->place_count; i++) {
        const NovaWmExplorerPlace *place = &p->places[i];
        bool drive = i >= NOVA_WM_EXPLORER_PLACE_COUNT;
        if (i == NOVA_WM_EXPLORER_PLACE_COUNT)
            GdiFillRect(RECT(c.x + 14, sy + 8 + (int)i * SIDE_ROW + 3, sw - 28, 1), UI_LINE);
        int y = sy + (drive ? 16 : 8) + (int)i * SIDE_ROW;
        if (place->current) {
            GdiRoundRect(RECT(c.x + 6, y, sw - 13, 30), 4, UI_HOVER, GDI_TRANSPARENT);
            GdiRoundRect(RECT(c.x + 6, y + 8, 3, 14), 1, UI_ACCENT, GDI_TRANSPARENT);
        }
        GdiColor color = place->current ? UI_TEXT : UI_TEXT2;
        AppDrawGlyph((Glyph)place->glyph, c.x + 18, y + 7, 16, color);
        if (drive)
            clip(bounds, RECT(c.x + 44, y > sv.y ? y : sv.y, sw - 52, 30 - (y > sv.y ? 0 : sv.y - y)));
        GdiTextT(c.x + 44, y + 7, place->label, color);
        if (drive) clip(bounds, sv);
    }
    GdiSetClip(bounds);
    UiPaintScrollbar(bar, c);
}

static void paint_rows(const NovaWmExplorerPaint *p, GdiRect c, GdiRect bounds,
                       const UINT32 *const *argb)
{
    const NovaWmScrollPaint *vb = &p->bars[NOVA_WM_EXPLORER_VERTICAL];
    const NovaWmScrollPaint *hb = &p->bars[NOVA_WM_EXPLORER_HORIZONTAL];
    GdiRect list = RECT(c.x + SIDE_W, c.y + TB_H + HDR_H, p->list_width, p->list_height);
    int lx = list.x - hb->pos;
    int size_x = lx + p->column_width - COLS_W;
    int type_x = size_x + 100;
    int name_width = size_x - 12 - list.x;
    if (name_width < 0) name_width = 0;
    clip(bounds, RECT(list.x, c.y + TB_H, list.w, HDR_H));
    GdiTextT(lx + 48, c.y + TB_H + 6, "Name", UI_TEXT2);
    bool drives = p->flags & NOVA_WM_EXPLORER_THIS_PC;
    GdiTextT(size_x, c.y + TB_H + 6, drives ? "Free space" : "Size", UI_TEXT2);
    GdiTextT(type_x, c.y + TB_H + 6, drives ? "Total size" : "Type", UI_TEXT2);
    GdiSetClip(bounds);
    GdiFillRect(RECT(c.x + SIDE_W, c.y + TB_H + HDR_H - 1, c.w - SIDE_W, 1), UI_LINE);

    clip(bounds, list);
    for (unsigned i = 0; i < p->row_count; i++) {
        const NovaWmExplorerRow *row = &p->rows[i];
        int y = list.y + (int)i * ROW_H;
        if ((int)i == p->selected_row)
            GdiRoundRect(RECT(lx + 6, y + 1, p->column_width - 12, ROW_H - 2), 4,
                         p->flags & NOVA_WM_EXPLORER_ACTIVE ? UI_SELECT : UI_HOVER, GDI_TRANSPARENT);
        if (drives) AppDrawGlyph(GL_PC, lx + 20, y + 6, 16, UI_TEXT);
        else AppPaintIcon(&row->icon, argb[i], lx + 18, y + 4, NOVA_WM_EXPLORER_ROW_ICON_SIDE);
        clip(bounds, RECT(list.x, list.y, name_width, list.h));
        GdiTextT(lx + 48, y + 6, row->name, UI_TEXT);
        clip(bounds, list);
        if (row->size[0]) GdiTextT(size_x, y + 6, row->size, UI_TEXT2);
        GdiTextT(type_x, y + 6, row->type, UI_TEXT2);
    }
    if (!p->row_count) GdiTextCenter(list.x, list.y + 40, list.w, "This folder is empty.", UI_TEXT3);
    GdiSetClip(bounds);
    UiPaintScrollbar(vb, c);
    UiPaintScrollbar(hb, c);
    if (vb->max > vb->page && hb->max > hb->page)
        GdiFillRect(RECT(list.x + list.w, list.y + list.h, UI_SB_W, UI_SB_W), UI_PANEL);
}

static bool ended(const char *s, size_t cap)
{
    for (size_t i = 0; i < cap; i++)
        if (!s[i]) return true;
    return false;
}

static bool valid_bar(const NovaWmScrollPaint *b, GdiRect c)
{
    return b->flags <= NOVA_WM_SCROLL_VERTICAL && b->held <= UI_SB_DOWN &&
           b->max >= 0 && b->page > 0 && b->pos >= 0 && b->pos <= UiScrollMaxPosition(b->max, b->page) &&
           b->x >= 0 && b->x <= c.w && b->y >= 0 && b->y <= c.h &&
           b->width >= 0 && b->width <= c.w - b->x && b->height >= 0 && b->height <= c.h - b->y;
}

static bool valid_snapshot(const NovaWmExplorerPaint *p, uint64_t gen, GdiRect c, ExplorerGetRowPixels pixels)
{
    if (!p || !gen || p->generation != gen || !ExplorerDirectoryDimensionsFit(c) ||
        c.x < -32768 || c.x > 32768 || c.y < -32768 || c.y > 32768 ||
        p->width != c.w || p->height != c.h || p->scale != (uint32_t)GdiScale() ||
        (p->scale != 1 && p->scale != 2) ||
        (p->flags & ~(NOVA_WM_EXPLORER_AURORA | NOVA_WM_EXPLORER_ACTIVE | NOVA_WM_EXPLORER_BACK |
                      NOVA_WM_EXPLORER_COPY | NOVA_WM_EXPLORER_PASTE | NOVA_WM_EXPLORER_ELLIPSIS |
                      NOVA_WM_EXPLORER_THIS_PC | NOVA_WM_EXPLORER_PREVIEW_EMPTY | NOVA_WM_EXPLORER_PREVIEW_DRIVE |
                      NOVA_WM_EXPLORER_PREVIEW_ITEM)) ||
        !p->crumb_count || p->crumb_count > NOVA_WM_EXPLORER_MAX_CRUMBS ||
        p->place_count < NOVA_WM_EXPLORER_PLACE_COUNT || p->place_count > NOVA_WM_EXPLORER_MAX_SIDEBAR ||
        p->row_count > NOVA_WM_EXPLORER_MAX_ROWS || p->selected_row < -1 || p->selected_row >= (int)p->row_count ||
        p->list_width <= 0 || p->list_width > c.w - SIDE_W ||
        p->list_height <= 0 || p->list_height > c.h - TB_H - HDR_H - STATUS_H ||
        p->column_width != (p->list_width > LIST_MIN_W ? p->list_width : LIST_MIN_W) ||
        p->bars[NOVA_WM_EXPLORER_HORIZONTAL].max != p->column_width ||
        p->bars[NOVA_WM_EXPLORER_HORIZONTAL].page != p->list_width ||
        p->bars[NOVA_WM_EXPLORER_SIDEBAR].max !=
            16 + (int)p->place_count * SIDE_ROW + (p->place_count > NOVA_WM_EXPLORER_PLACE_COUNT ? 8 : 0))
        return false;
    if (!ended(p->item_count, sizeof(p->item_count)) || !ended(p->status, sizeof(p->status))) return false;
    for (int i = 0; i < 3; i++)
        if (!valid_bar(&p->bars[i], c)) return false;
    if (!ExplorerSidebarLabelsFit(c, (int)p->place_count, p->bars[NOVA_WM_EXPLORER_SIDEBAR].pos))
        return false;
    bool drives = p->flags & NOVA_WM_EXPLORER_THIS_PC;
    uint32_t preview_flags = p->flags & (NOVA_WM_EXPLORER_PREVIEW_EMPTY | NOVA_WM_EXPLORER_PREVIEW_DRIVE |
                                         NOVA_WM_EXPLORER_PREVIEW_ITEM);
    int preview = ExplorerPreviewWidth(c, p->flags & NOVA_WM_EXPLORER_AURORA);
    if ((preview_flags != 0) != (preview != 0) || (preview_flags & (preview_flags - 1)) ||
        (preview_flags == NOVA_WM_EXPLORER_PREVIEW_EMPTY && p->selected_row != -1) ||
        (drives ? preview_flags == NOVA_WM_EXPLORER_PREVIEW_ITEM : preview_flags == NOVA_WM_EXPLORER_PREVIEW_DRIVE))
        return false;

    const NovaWmScrollPaint *vb = &p->bars[NOVA_WM_EXPLORER_VERTICAL];
    if (drives && ((p->flags & (NOVA_WM_EXPLORER_COPY | NOVA_WM_EXPLORER_PASTE)) ||
                   vb->max != (int)p->place_count - NOVA_WM_EXPLORER_PLACE_COUNT + 1))
        return false;
    if (drives || preview) {
        int rows = vb->max - vb->pos;
        if (rows > vb->page) rows = vb->page + 1;
        GdiRect full = RECT(SIDE_W, TB_H + HDR_H, c.w - SIDE_W - preview, c.h - TB_H - HDR_H - STATUS_H);
        GdiRect list = ExplorerListViewport(full, vb->max);
        int page = list.h / ROW_H;
        if (page < 1) page = 1;
        if (vb->page != page || p->row_count != (unsigned)rows ||
            p->list_width != list.w || p->list_height != list.h)
            return false;
    }
    for (unsigned i = 0; i < p->crumb_count; i++)
        if (!ended(p->crumbs[i], sizeof(p->crumbs[i]))) return false;
    for (unsigned i = 0; i < p->place_count; i++) {
        const NovaWmExplorerPlace *place = &p->places[i];
        if (place->glyph > GL_BLUETOOTH || place->current > 1 || !ended(place->label, sizeof(place->label)))
            return false;
    }
    for (unsigned i = 0; i < p->row_count; i++) {
        const NovaWmExplorerRow *row = &p->rows[i];
        const NovaWmIconPaint *icon = &row->icon;
        bool valid_icon = drives ? icon->kind == NOVA_WM_ICON_NONE
                                 : (icon->kind == NOVA_WM_ICON_ARGB && pixels) || icon->kind == NOVA_WM_ICON_FILE ||
                                   (icon->kind == NOVA_WM_ICON_PROGRAM && ended(icon->label, sizeof(icon->label))) ||
                                   (icon->kind == NOVA_WM_ICON_FOLDER && icon->app_id <= FOLDER_PROJECTS);
        if (!valid_icon || !ended(row->name, sizeof(row->name)) || !ended(row->size, sizeof(row->size)) ||
            !ended(row->type, sizeof(row->type)))
            return false;
    }
    return true;
}

static bool valid_drive_preview(const NovaWmExplorerPaint *p, const NovaWmExplorerDrivePreview *preview,
                                const UINT32 *pixels)
{
    if (!(p->flags & NOVA_WM_EXPLORER_PREVIEW_DRIVE)) return !preview && !pixels;
    const NovaWmScrollPaint *vb = &p->bars[NOVA_WM_EXPLORER_VERTICAL];
    if (!preview || preview->generation != p->generation || preview->scale != p->scale || preview->reserved ||
        preview->drive_index >= (unsigned)vb->max || preview->drive_letter > 'Z' ||
        (preview->drive_index == 0 ? preview->drive_letter != 'C' : preview->drive_letter < 'D') ||
        !ended(preview->name, sizeof(preview->name)) || !ended(preview->items, sizeof(preview->items)))
        return false;
    int slot = (int)preview->drive_index - vb->pos;
    if ((slot >= 0 && slot < (int)p->row_count ? slot : -1) != p->selected_row)
        return false;
    if (preview->icon.kind == NOVA_WM_ICON_ARGB) return pixels != NULL;
    return preview->icon.kind == NOVA_WM_ICON_FOLDER && preview->icon.app_id <= FOLDER_PROJECTS && !pixels;
}

static bool preview_is_image(const NovaWmExplorerItemPreview *item)
{
    return item->kind == NOVA_WM_EXPLORER_ITEM_PNG || item->kind == NOVA_WM_EXPLORER_ITEM_ICON;
}

size_t ExplorerItemPreviewAssetBytes(const NovaWmExplorerItemPreview *item)
{
    if (!item || (item->scale != 1 && item->scale != 2)) return 0;
    if (item->icon.kind == NOVA_WM_ICON_ARGB) {
        size_t side;
        if (item->kind == NOVA_WM_EXPLORER_ITEM_FOLDER) side = NOVA_WM_EXPLORER_DRIVE_ICON_SIDE;
        else if (item->kind == NOVA_WM_EXPLORER_ITEM_FILE) side = NOVA_WM_EXPLORER_ITEM_FILE_ICON_SIDE;
        else return 0;
        side *= item->scale;
        return side * side * sizeof(UINT32);
    }
    if (!preview_is_image(item) || item->icon.kind != NOVA_WM_ICON_NONE ||
        !item->image_width || !item->image_height ||
        item->image_width > NOVA_WM_EXPLORER_ITEM_IMAGE_WIDTH * item->scale ||
        item->image_height > NOVA_WM_EXPLORER_ITEM_IMAGE_HEIGHT * item->scale ||
        item->image_width % item->scale || item->image_height % item->scale)
        return 0;
    return (size_t)item->image_width * item->image_height * sizeof(UINT32);
}

static bool same_name(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static bool valid_item_preview(const NovaWmExplorerPaint *p, const NovaWmExplorerItemPreview *item,
                               const UINT32 *pixels)
{
    if (!(p->flags & NOVA_WM_EXPLORER_PREVIEW_ITEM)) return !item && !pixels;
    const NovaWmScrollPaint *vb = &p->bars[NOVA_WM_EXPLORER_VERTICAL];
    if (!item || item->generation != p->generation || item->scale != p->scale || item->reserved ||
        item->item_index >= (unsigned)vb->max ||
        !ended(item->name, sizeof(item->name)) || !ended(item->type, sizeof(item->type)) ||
        !ended(item->size, sizeof(item->size)) || !ended(item->dimensions, sizeof(item->dimensions)))
        return false;

    int slot = (int)item->item_index - vb->pos;
    bool visible = slot >= 0 && slot < (int)p->row_count;
    if ((visible ? slot : -1) != p->selected_row || (visible && !same_name(p->rows[slot].name, item->name)))
        return false;

    if (item->kind != NOVA_WM_EXPLORER_ITEM_FOLDER && visible &&
        !same_name(p->rows[slot].type, item->type))
        return false;
    if (preview_is_image(item)) {
        bool png = item->kind == NOVA_WM_EXPLORER_ITEM_PNG;
        return png == same_name(item->type, "PNG image") && (!png || item->dimensions[0]) &&
               ExplorerItemPreviewAssetBytes(item) && pixels;
    }
    if (item->image_width || item->image_height || item->dimensions[0]) return false;
    if (item->kind == NOVA_WM_EXPLORER_ITEM_FILE)
        return item->icon.kind == NOVA_WM_ICON_ARGB ? pixels != NULL :
               item->icon.kind == NOVA_WM_ICON_FILE && !pixels;
    if (item->kind != NOVA_WM_EXPLORER_ITEM_FOLDER || !same_name(item->type, "Folder"))
        return false;
    if (item->icon.kind == NOVA_WM_ICON_ARGB) return pixels != NULL;
    return item->icon.kind == NOVA_WM_ICON_FOLDER && item->icon.app_id <= FOLDER_PROJECTS && !pixels;
}

bool ExplorerPaintSnapshotWithPreviews(const NovaWmExplorerPaint *p, uint64_t generation, GdiRect c,
                                       ExplorerGetRowPixels pixels, void *context,
                                       const NovaWmExplorerDrivePreview *preview, const UINT32 *preview_pixels,
                                       const NovaWmExplorerItemPreview *item, const UINT32 *item_pixels)
{
    if (!valid_snapshot(p, generation, c, pixels) || !valid_drive_preview(p, preview, preview_pixels) ||
        !valid_item_preview(p, item, item_pixels))
        return false;
    const UINT32 *argb[NOVA_WM_EXPLORER_MAX_ROWS] = {0};
    for (unsigned i = 0; i < p->row_count; i++) {
        if (p->rows[i].icon.kind != NOVA_WM_ICON_ARGB) continue;
        argb[i] = pixels(context, i);
        if (!argb[i]) return false;
    }
    GdiRect saved = GdiClipRect(), bounds = intersect(saved, c);
    if (bounds.w <= 0 || bounds.h <= 0) return true;

    GdiSetClip(bounds);
    paint_toolbar(p, c, bounds);
    paint_sidebar(p, c, bounds);
    paint_rows(p, c, bounds, argb);
    if (preview || item || (p->flags & NOVA_WM_EXPLORER_PREVIEW_EMPTY)) {
        GdiRect pane = off(ExplorerPreviewRect(c), c);
        clip(bounds, pane);
        ExplorerPaintPreviewBase(pane);
        if (preview) {
            GdiRect image = ExplorerPaintPreviewCard(pane);
            GdiRect mark = ExplorerPreviewIconRect(image, true);
            AppPaintIcon(&preview->icon, preview_pixels, mark.x, mark.y, mark.w);
            ExplorerPaintPreviewDetails(pane, c, preview->name, "Folder", preview->items, NULL);
        } else if (item) {
            GdiRect image = ExplorerPaintPreviewCard(pane);
            if (preview_is_image(item)) {
                int w = (int)(item->image_width / item->scale), h = (int)(item->image_height / item->scale);
                GdiDrawImageDevice(image.x + (image.w - w) / 2, image.y + (image.h - h) / 2, item_pixels,
                                   (int)item->image_width, (int)item->image_height);
            } else {
                GdiRect mark = ExplorerPreviewIconRect(image, item->kind == NOVA_WM_EXPLORER_ITEM_FOLDER);
                AppPaintIcon(&item->icon, item_pixels, mark.x, mark.y, mark.w);
            }
            ExplorerPaintPreviewDetails(pane, c, item->name, item->type, item->size, item->dimensions);
        } else {
            ExplorerPaintPreviewHint(pane);
        }
        GdiSetClip(bounds);
    }
    GdiFillRect(RECT(c.x + SIDE_W, c.y + c.h - STATUS_H, c.w - SIDE_W, STATUS_H), UI_PANEL);
    GdiFillRect(RECT(c.x + SIDE_W, c.y + c.h - STATUS_H, c.w - SIDE_W, 1), UI_LINE);
    GdiTextT(c.x + SIDE_W + 12, c.y + c.h - STATUS_H + 5, p->item_count, UI_TEXT2);
    if (p->status[0]) GdiTextT(c.x + SIDE_W + 110, c.y + c.h - STATUS_H + 5, p->status, UI_TEXT3);
    GdiSetClip(saved);
    return true;
}

bool ExplorerPaintSnapshotWithDrivePreview(const NovaWmExplorerPaint *p, uint64_t generation, GdiRect c,
                                           ExplorerGetRowPixels pixels, void *context,
                                           const NovaWmExplorerDrivePreview *preview, const UINT32 *preview_pixels)
{
    return ExplorerPaintSnapshotWithPreviews(p, generation, c, pixels, context, preview, preview_pixels, NULL, NULL);
}

bool ExplorerPaintSnapshot(const NovaWmExplorerPaint *p, uint64_t generation, GdiRect c,
                           ExplorerGetRowPixels pixels, void *context)
{
    return ExplorerPaintSnapshotWithDrivePreview(p, generation, c, pixels, context, NULL, NULL);
}
