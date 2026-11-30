/* Draw-only App Store viewport. The packet contains no action targets. */
#pragma once

#include "nova_wm_scroll.h"
#include "nova_wm_icon.h"

#define NOVA_WM_STORE_ROWS 32
#define NOVA_WM_STORE_MAX_APPS 256
#define NOVA_WM_STORE_ICON_SIDE 28
#define NOVA_WM_STORE_ICON_PIXELS (4 * NOVA_WM_STORE_ICON_SIDE * NOVA_WM_STORE_ICON_SIDE)

enum {
    CAT_ALL, CAT_UTILITIES, CAT_INTERNET, CAT_MEDIA, CAT_GRAPHICS, CAT_OFFICE,
    CAT_DEVELOPER, CAT_RUNTIMES, CAT_INSTALLED, CAT_UPDATES, CAT_COUNT
};
enum { BTN_GET, BTN_CANCEL, BTN_INSTALL, BTN_RUN, BTN_OPEN, BTN_NONE, BTN_COUNT };
enum { UB_NONE, UB_CHECK, UB_UPDATE, UB_RESTART, UB_COUNT };
enum {
    STORE_REFRESHING = 1u << 0, STORE_UPDATE_PRESSED = 1u << 1,
    STORE_UPDATE_BAD = 1u << 2, STORE_UPDATE_DOWNLOADING = 1u << 3,
    STORE_HEADER_FLAGS = (1u << 4) - 1,
    STORE_ROW_PRESSED = 1u << 0, STORE_ROW_BAD_STATUS = 1u << 1,
    STORE_ROW_BADGE_PASSED = 1u << 2, STORE_ROW_UNPACKING = 1u << 3,
    STORE_ROW_FLAGS = (1u << 4) - 1
};

typedef struct {
    uint32_t category, count, flags, update_button;
    NovaWmScrollPaint bar;
    char count_text[32], catalog_status[96], nightly[64];
    char installed_version[256], update_status[256], update_notice[160], update_channel[256];
} NovaWmStoreHeader;

typedef struct {
    uint32_t color, button, flags;
    char name[81], publisher[101], summary[321], label[5], badge[40], status[96];
} NovaWmStoreRow;

typedef struct {
    uint64_t generation;
    uint32_t first_row, row_count;
    NovaWmStoreHeader header;
    NovaWmStoreRow rows[NOVA_WM_STORE_ROWS];
    uint32_t reserved;
} NovaWmStorePaint;

typedef struct {
    NovaWmStorePaint viewport;
    NovaWmIconPaint icon;
    uint32_t scale, reserved;
    uint32_t pixels[NOVA_WM_STORE_ICON_PIXELS];
} NovaWmStoreScenePaint;

_Static_assert(sizeof(NovaWmStoreHeader) == 1172, "Store header ABI");
_Static_assert(sizeof(NovaWmStoreRow) == 656, "Store row ABI");
_Static_assert(sizeof(NovaWmStorePaint) == 22184, "Store viewport ABI");
_Static_assert(sizeof(NovaWmStoreScenePaint) == 34752, "Store scene viewport ABI");
