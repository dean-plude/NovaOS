/* Explorer geometry shared by the native input adapter and directory view. */
#pragma once

#ifndef EXPLORER_RECT
#include "../gdi/gdi.h"
#define EXPLORER_RECT RECT
#endif
#include "../../include/nova_wm_explorer.h"

#define TB_H     48
#define SIDE_W   184
#define HDR_H    28
#define ROW_H    28
#define STATUS_H 26
#define SIDE_ROW 32
#define COLS_W   250
#define LIST_MIN_W (48 + 200 + COLS_W)
#define CRUMB_CHEVRON 18
#define EXPLORER_PREVIEW_W (NOVA_WM_EXPLORER_ITEM_IMAGE_WIDTH + 32)

static inline GdiRect r_back(void)         { return EXPLORER_RECT(8, 8, 32, 32); }
static inline GdiRect r_up(void)           { return EXPLORER_RECT(42, 8, 32, 32); }
static inline GdiRect r_newdir(GdiRect c)  { return EXPLORER_RECT(c.w - 196, 8, 92, 32); }
static inline GdiRect r_newfile(GdiRect c) { return EXPLORER_RECT(c.w - 98, 8, 88, 32); }
static inline GdiRect r_copy(GdiRect c)    { return EXPLORER_RECT(c.w - 372, 8, 84, 32); }
static inline GdiRect r_paste(GdiRect c)   { return EXPLORER_RECT(c.w - 284, 8, 84, 32); }
static inline GdiRect r_crumbs(GdiRect c)  { return EXPLORER_RECT(84, 8, c.w - 84 - 382, 32); }
static inline GdiRect r_side(GdiRect c)    { return EXPLORER_RECT(0, TB_H, SIDE_W - 1, c.h - TB_H); }

static inline int ExplorerPreviewWidth(GdiRect c, bool aurora)
{
    return aurora && c.w >= SIDE_W + LIST_MIN_W + EXPLORER_PREVIEW_W && c.h >= 400 ? EXPLORER_PREVIEW_W : 0;
}

static inline GdiRect ExplorerListViewport(GdiRect full, int rows)
{
    bool vertical = false, horizontal = false;
    for (int pass = 0; pass < 2; pass++) {
        horizontal = LIST_MIN_W > full.w - (vertical ? UI_SB_W : 0);
        vertical = rows > (full.h - (horizontal ? UI_SB_W : 0)) / ROW_H;
    }
    return EXPLORER_RECT(full.x, full.y, full.w - (vertical ? UI_SB_W : 0), full.h - (horizontal ? UI_SB_W : 0));
}

static inline GdiRect ExplorerPreviewRect(GdiRect c)
{
    return EXPLORER_RECT(c.w - EXPLORER_PREVIEW_W, TB_H, EXPLORER_PREVIEW_W, c.h - TB_H - STATUS_H);
}

static inline GdiRect r_preview_open(GdiRect c) { return EXPLORER_RECT(c.w - EXPLORER_PREVIEW_W + 16, c.h - STATUS_H - 48, 76, 32); }
static inline GdiRect r_preview_copy(GdiRect c) { return EXPLORER_RECT(c.w - EXPLORER_PREVIEW_W + 100, c.h - STATUS_H - 48, 104, 32); }

static inline GdiRect off(GdiRect r, GdiRect c)
{
    return EXPLORER_RECT(r.x + c.x, r.y + c.y, r.w, r.h);
}

static inline bool ExplorerDirectoryDimensionsFit(GdiRect c)
{
    return c.w >= 480 && c.w <= 32768 && c.h >= TB_H + HDR_H + STATUS_H + UI_SB_W + 1 && c.h <= 32768;
}

/* The native drive-label subclip can otherwise extend past the client. */
static inline bool ExplorerSidebarLabelsFit(GdiRect c, int place_count, int scroll)
{
    return place_count <= NOVA_WM_EXPLORER_PLACE_COUNT ||
           TB_H + 16 + (place_count - 1) * SIDE_ROW - scroll + 7 + GDI_FONT_H <= c.h;
}

static inline GdiRect ExplorerPreviewIconRect(GdiRect image, bool folder)
{
    int side = folder ? NOVA_WM_EXPLORER_DRIVE_ICON_SIDE : NOVA_WM_EXPLORER_ITEM_FILE_ICON_SIDE;
    return EXPLORER_RECT(image.x + (image.w - side) / 2, image.y + (folder ? 26 : 30), side, side);
}

int ExplorerCrumbFirst(GdiRect bar, const char *const *labels, int count);
int ExplorerCrumbStartX(GdiRect bar, bool ellipsis);
void ExplorerPaintCommand(GdiRect r, Glyph glyph, const char *label, bool enabled);
void ExplorerPaintPreviewBase(GdiRect pane);
void ExplorerPaintPreviewHint(GdiRect pane);
GdiRect ExplorerPaintPreviewCard(GdiRect pane);
void ExplorerPaintPreviewDetails(GdiRect pane, GdiRect client, const char *name,
                                 const char *type, const char *size, const char *dimensions);
