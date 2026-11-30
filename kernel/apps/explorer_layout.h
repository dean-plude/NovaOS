/* Explorer geometry shared by the native input adapter and directory view. */
#pragma once

#include "../gdi/gdi.h"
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

static inline GdiRect r_back(void)         { return RECT(8, 8, 32, 32); }
static inline GdiRect r_up(void)           { return RECT(42, 8, 32, 32); }
static inline GdiRect r_newdir(GdiRect c)  { return RECT(c.w - 196, 8, 92, 32); }
static inline GdiRect r_newfile(GdiRect c) { return RECT(c.w - 98, 8, 88, 32); }
static inline GdiRect r_copy(GdiRect c)    { return RECT(c.w - 372, 8, 84, 32); }
static inline GdiRect r_paste(GdiRect c)   { return RECT(c.w - 284, 8, 84, 32); }
static inline GdiRect r_crumbs(GdiRect c)  { return RECT(84, 8, c.w - 84 - 382, 32); }
static inline GdiRect r_side(GdiRect c)    { return RECT(0, TB_H, SIDE_W - 1, c.h - TB_H); }

static inline GdiRect off(GdiRect r, GdiRect c)
{
    return RECT(r.x + c.x, r.y + c.y, r.w, r.h);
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

int ExplorerCrumbFirst(GdiRect bar, const char *const *labels, int count);
int ExplorerCrumbStartX(GdiRect bar, bool ellipsis);
void ExplorerPaintCommand(GdiRect r, Glyph glyph, const char *label, bool enabled);
