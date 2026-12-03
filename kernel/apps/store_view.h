#pragma once

#include "../../include/nova_wm_store.h"
#ifndef STORE_RECT
#include "../gdi/gdi.h"
#define STORE_RECT RECT
#endif

enum { STORE_SIDE = 180, STORE_HEAD = 56, STORE_ROW = 84 };
extern const char *const StoreCategoryNames[CAT_COUNT];

GdiRect StoreListRect(GdiRect client, bool scroll);
GdiRect StoreRefreshRect(GdiRect client);
GdiRect StoreBarRect(GdiRect client);
GdiRect StoreCategoryRect(int index);
GdiRect StoreButtonRect(GdiRect list, int row_y);
GdiRect StoreUpdateButtonRect(GdiRect list);
int StoreRowY(GdiRect list, int ordinal, int scroll);
bool StoreRowIntersects(GdiRect list, int y);

/* Native text borrows the current catalog under the desktop/files locks.
 * Packet replay points at owned, validated strings in the copied viewport. */
enum { STORE_ROW_READ_ONLY = 1u << 31 };

typedef struct {
    uint32_t color, button, flags;
    const char *name, *publisher, *summary, *label, *badge, *status;
} StoreRowView;

typedef void (*StoreReadRow)(void *context, unsigned ordinal, StoreRowView *row);
typedef void (*StoreDrawIcon)(void *context, int x, int y, int size);

void StorePaintView(const NovaWmStoreHeader *header, GdiRect client,
                    StoreReadRow read_row, void *rows, StoreDrawIcon icon, void *icon_context);
bool StorePaintSnapshot(const NovaWmStorePaint *snapshot, uint64_t generation, GdiRect client,
                        StoreDrawIcon icon, void *icon_context);
