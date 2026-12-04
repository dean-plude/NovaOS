/* Shared Start panel, search results and footer visuals. */
#pragma once

#include "../../../../kernel/gdi/gdi.h"
#include "../../../../include/nova_wm_start_search.h"

typedef struct {
    GdiRect search, body;
} StartSearchLayout;

typedef struct {
    GdiRect user, controls[3];
} StartFooterHits;

typedef const UINT32 *(*StartGetIconPixels)(void *context, unsigned index);

StartSearchLayout StartSearchLayoutFor(GdiRect panel);
void StartPaintPanel(GdiRect panel, bool aurora);
StartFooterHits StartFooterLayoutFor(GdiRect panel, const NovaWmStartFooterPaint *footer);
void StartPaintFooter(GdiRect panel, const NovaWmStartFooterPaint *footer, const StartFooterHits *hits,
                     const UINT32 *picture);

/* Paint after the windows, before the dock or any other ordinary overlays. */
void StartPaintSearchSnapshot(const NovaWmStartSearchPaint *snapshot, StartGetIconPixels pixels, void *context,
                              const UINT32 *picture);
