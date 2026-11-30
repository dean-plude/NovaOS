/* Private fixed-width Explorer view for one compositor scene. */
#pragma once

#include "nova_wm_icon.h"
#include "nova_wm_scroll.h"

#define NOVA_WM_EXPLORER_MAX_ROWS 128
#define NOVA_WM_EXPLORER_MAX_ARGB 32
#define NOVA_WM_EXPLORER_MAX_ICON_PIXELS (4 * NOVA_WM_EXPLORER_ROW_ICON_SIDE * NOVA_WM_EXPLORER_ROW_ICON_SIDE)
#define NOVA_WM_EXPLORER_MAX_CRUMBS 12
#define NOVA_WM_EXPLORER_PLACE_COUNT 7
#define NOVA_WM_EXPLORER_MAX_SIDEBAR (NOVA_WM_EXPLORER_PLACE_COUNT + 23)
#define NOVA_WM_EXPLORER_ROW_ICON_SIDE 20
#define NOVA_WM_EXPLORER_NAME_CAP 256
#define NOVA_WM_EXPLORER_DRIVE_ICON_SIDE 72
#define NOVA_WM_EXPLORER_DRIVE_ICON_MAX_BYTES (4u * 4u * NOVA_WM_EXPLORER_DRIVE_ICON_SIDE * NOVA_WM_EXPLORER_DRIVE_ICON_SIDE)
#define NOVA_WM_EXPLORER_DRIVE_ICON_SLICE_MAX (64u * 1024u)
#define NOVA_WM_EXPLORER_ITEM_FILE_ICON_SIDE 64
#define NOVA_WM_EXPLORER_ITEM_IMAGE_WIDTH 188
#define NOVA_WM_EXPLORER_ITEM_IMAGE_HEIGHT 126
#define NOVA_WM_EXPLORER_ITEM_MAX_BYTES \
    (4u * 4u * NOVA_WM_EXPLORER_ITEM_IMAGE_WIDTH * NOVA_WM_EXPLORER_ITEM_IMAGE_HEIGHT)
#define NOVA_WM_EXPLORER_ITEM_SLICE_MAX (64u * 1024u)

/* Explorer asset requests carry the native window and the row or byte offset. */
static inline uint64_t NovaWmExplorerAssetOffset(uint32_t window, uint32_t offset)
{
    return ((uint64_t)window << 32) | offset;
}

enum {
    NOVA_WM_EXPLORER_AURORA    = 1u << 0,
    NOVA_WM_EXPLORER_ACTIVE    = 1u << 1,
    NOVA_WM_EXPLORER_BACK      = 1u << 2,
    NOVA_WM_EXPLORER_COPY      = 1u << 3,
    NOVA_WM_EXPLORER_PASTE     = 1u << 4,
    NOVA_WM_EXPLORER_ELLIPSIS  = 1u << 5,
    NOVA_WM_EXPLORER_THIS_PC   = 1u << 6,
    NOVA_WM_EXPLORER_PREVIEW_EMPTY = 1u << 7,
    NOVA_WM_EXPLORER_PREVIEW_DRIVE = 1u << 8,
    NOVA_WM_EXPLORER_PREVIEW_ITEM = 1u << 9,
};

enum { NOVA_WM_EXPLORER_VERTICAL, NOVA_WM_EXPLORER_HORIZONTAL, NOVA_WM_EXPLORER_SIDEBAR };

typedef struct NovaWmExplorerRow {
    NovaWmIconPaint icon;
    /* Drive rows use no icon asset and carry the label, free space and total. */
    char name[NOVA_WM_EXPLORER_NAME_CAP], size[24], type[32];
} NovaWmExplorerRow;

typedef struct NovaWmExplorerPlace {
    uint32_t glyph, current;
    char label[80];
} NovaWmExplorerPlace;

typedef struct NovaWmExplorerPaint {
    uint64_t generation;
    int32_t width, height, list_width, list_height, column_width;
    uint32_t scale, flags, row_count, crumb_count, place_count;
    int32_t selected_row; /* index in rows, -1 if outside the viewport */
    char item_count[48], status[80];
    NovaWmScrollPaint bars[3];
    char crumbs[NOVA_WM_EXPLORER_MAX_CRUMBS][NOVA_WM_EXPLORER_NAME_CAP];
    NovaWmExplorerPlace places[NOVA_WM_EXPLORER_MAX_SIDEBAR];
    NovaWmExplorerRow rows[NOVA_WM_EXPLORER_MAX_ROWS];
} NovaWmExplorerPaint;

/* Scene-bound extension. A selected drive can be outside the visible rows. */
typedef struct NovaWmExplorerDrivePreview {
    uint64_t generation;
    uint32_t scale, drive_index, drive_letter, reserved;
    NovaWmIconPaint icon;
    char name[NOVA_WM_EXPLORER_NAME_CAP], items[32];
} NovaWmExplorerDrivePreview;

enum {
    NOVA_WM_EXPLORER_ITEM_FOLDER = 1,
    NOVA_WM_EXPLORER_ITEM_PNG = 2,
    NOVA_WM_EXPLORER_ITEM_FILE = 3,
    NOVA_WM_EXPLORER_ITEM_ICON = 4,
};

/* A directory item can be selected even while its row is scrolled out.
 * Folder and generic icons use logical square assets. Decoded file images
 * carry a straight-alpha ARGB rectangle already fitted at the device scale. */
typedef struct NovaWmExplorerItemPreview {
    uint64_t generation;
    uint32_t scale, item_index, kind, image_width, image_height, reserved;
    NovaWmIconPaint icon;
    char name[NOVA_WM_EXPLORER_NAME_CAP], type[32], size[32], dimensions[40];
} NovaWmExplorerItemPreview;

_Static_assert(offsetof(NovaWmExplorerItemPreview, icon) == 32, "WM Explorer item preview icon ABI");
_Static_assert(sizeof(NovaWmExplorerItemPreview) == 408, "WM Explorer item preview ABI");

_Static_assert(offsetof(NovaWmExplorerDrivePreview, icon) == 24, "WM Explorer preview icon ABI");
_Static_assert(sizeof(NovaWmExplorerDrivePreview) == 328, "WM Explorer preview ABI");

_Static_assert(sizeof(NovaWmExplorerRow) == 328, "WM Explorer row ABI");
_Static_assert(sizeof(NovaWmExplorerPlace) == 88, "WM Explorer place ABI");
_Static_assert(offsetof(NovaWmExplorerPaint, rows) == 6000, "WM Explorer rows layout");
_Static_assert(sizeof(NovaWmExplorerPaint) == 47984, "WM Explorer paint ABI");
