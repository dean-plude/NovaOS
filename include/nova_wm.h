/* Private control protocol between the NovaOS kernel and nova-wm.exe. */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "nova_wm_surface.h"

#define NOVA_WM_PROTOCOL_VERSION 2
#define NOVA_WM_WAIT_MAX_MS 1000

#define NOVA_WM_SCENE_ICON_SIDE 16
#define NOVA_WM_SCENE_ICON_SCALE_MAX 2

enum {
    NOVA_WM_SCENE_ICON_NONE,          /* frame's accent dot */
    NOVA_WM_SCENE_ICON_ARGB,          /* device-size straight-alpha 0xAARRGGBB */
    NOVA_WM_SCENE_ICON_TILE,          /* shared program glyph with icon_tint */
};

enum {
    NOVA_WM_REGISTER = 1,
    NOVA_WM_WAIT = 2,
    NOVA_WM_ACK = 3,
    NOVA_WM_DISPLAY_ACQUIRE = 4,
    NOVA_WM_DISPLAY_PRESENT = 5,
    NOVA_WM_DISPLAY_RELEASE = 6,
    NOVA_WM_LIST_SURFACES = 7,
    NOVA_WM_COPY_SURFACE = 8,
    NOVA_WM_SCENE_QUERY = 9,
    NOVA_WM_SCENE_PRESENT = 10,
    NOVA_WM_SCENE_BACKGROUND_RETIRED = 11,
    NOVA_WM_SCENE_FRAMES = 12,
    NOVA_WM_SCENE_ICON = 13,
    NOVA_WM_SCENE_REDRAW = 14,
    NOVA_WM_SCENE_DEFER = 15,
    NOVA_WM_SCENE_TRAY_RETIRED = 16,
    NOVA_WM_SCENE_NOTEPAD = 17,
    NOVA_WM_SCENE_DOCK = 20,
    NOVA_WM_SCENE_DOCK_ICON = 21,
    NOVA_WM_SCENE_START_SEARCH = 22,
    NOVA_WM_SCENE_START_SEARCH_ICON = 23,
    NOVA_WM_SCENE_TERMINAL = 26,
    NOVA_WM_SCENE_SWITCHER = 28,
    NOVA_WM_SCENE_SWITCHER_ICON = 29,
    NOVA_WM_SCENE_START_HOME = 32,
    NOVA_WM_SCENE_START_HOME_ICON = 33,
    NOVA_WM_SCENE_EXPLORER = 34,
    NOVA_WM_SCENE_EXPLORER_ICON = 35,
    NOVA_WM_SCENE_SETTINGS_SYSTEM = 38,
    NOVA_WM_SCENE_BACKDROP = 39,
    NOVA_WM_SCENE_WALLPAPER_PIXELS = 40,
    NOVA_WM_SCENE_WORKSPACE = 41,
    NOVA_WM_SCENE_WORKSPACE_ICON = 42,
    NOVA_WM_SCENE_CONTEXT_MENU = 43,
    NOVA_WM_SCENE_PHOTOS = 46,
    NOVA_WM_SCENE_PHOTOS_PIXELS = 47,
    NOVA_WM_SCENE_START_AVATAR = 50,
    NOVA_WM_SCENE_EXPLORER_DRIVE = 51,
    NOVA_WM_SCENE_EXPLORER_DRIVE_PIXELS = 52,
    NOVA_WM_SCENE_SETTINGS_DISPLAY = 53,
    NOVA_WM_SCENE_WELCOME = 54,
    NOVA_WM_SCENE_STORE = 56,
    NOVA_WM_SCENE_EXPLORER_ITEM = 58,
    NOVA_WM_SCENE_EXPLORER_ITEM_PIXELS = 59,
    NOVA_WM_SCENE_SETTINGS_SOUND = 66,
    NOVA_WM_SCENE_SETTINGS_STORAGE = 67,
    NOVA_WM_SCENE_SETTINGS_BACKGROUND = 68,
    NOVA_WM_SCENE_SETTINGS_BACKGROUND_PIXELS = 69,
    NOVA_WM_SCENE_SETTINGS_TIME_LANGUAGE = 70,
    NOVA_WM_SCENE_SETTINGS_ABOUT = 71,
    NOVA_WM_SCENE_SETTINGS_APPS = 72,
    NOVA_WM_SCENE_SETTINGS_APPS_ICON = 73,
    NOVA_WM_SCENE_SETTINGS_PRINTERS = 74,
    NOVA_WM_SCENE_SETTINGS_NETWORK = 75,
    NOVA_WM_SCENE_SETTINGS_WIFI = 76,
    NOVA_WM_SCENE_SETTINGS_FIREWALL = 77,
    NOVA_WM_SCENE_SETTINGS_BLUETOOTH = 78,
    NOVA_WM_SCENE_SETTINGS_ACCOUNTS = 79,
    NOVA_WM_SCENE_SETTINGS_ICONS = 80,
    NOVA_WM_SCENE_SETTINGS_ICONS_ASSET = 81,
    NOVA_WM_SCENE_SETTINGS_ACCOUNTS_ASSET = 82,
    NOVA_WM_SCENE_PLACEHOLDER = 83,
    NOVA_WM_SCENE_NETWORK_PROMPT = 84,
    NOVA_WM_FRAME_METRICS_APPLY = 87,
};

enum {
    NOVA_WM_EVENT_NONE = 0,
    NOVA_WM_EVENT_PING = 1,
    NOVA_WM_EVENT_DISPLAY_GRANT = 2,
    NOVA_WM_EVENT_DISPLAY_ACK = 3,
    NOVA_WM_EVENT_SCENE_GRANT = 4,
    NOVA_WM_EVENT_SCENE_ACK = 5,
    NOVA_WM_EVENT_SCENE_FRAMES = 6,
    NOVA_WM_EVENT_SCENE_DIRTY = 7, /* coalesced wake: compose the current scene */
    NOVA_WM_EVENT_SURFACE_LIST = 4,
    NOVA_WM_EVENT_CONSENT_REJOIN = 20,
};

typedef struct NovaWmRequest {
    uint32_t size;
    uint16_t version;
    uint16_t operation;
    uint64_t epoch;
    uint64_t sequence;
    uint32_t wait_ms;
    uint32_t reserved;
} NovaWmRequest;

/* Theme supplied logical metrics shared by frame layout and hit testing. */
typedef struct NovaWmFrameMetricsRequest {
    NovaWmRequest header;
    int32_t caption_height, button_width, close_button_width, button_height, button_gap, button_inset;
    int32_t button_side, title_alignment, corner_radius;
} NovaWmFrameMetricsRequest;

typedef struct NovaWmReply {
    uint32_t size;
    uint16_t version;
    uint16_t event;
    uint64_t epoch;
    uint64_t sequence;
    uint32_t session;
    uint32_t reserved;
} NovaWmReply;

/* The fixed test rectangle is in desktop logical pixels. The mapping
 * holds stride-byte COLORREF rows; the producer keeps it stable until ACK. */
#define NOVA_WM_DISPLAY_SIDE 32

typedef struct NovaWmDisplayGrant {
    NovaWmReply header;
    uint64_t generation;
    uint64_t grant;
    uint64_t address;
    uint32_t bytes;
    uint32_t stride;
    int32_t x, y;
    uint32_t width, height;
    uint32_t scale;
    uint32_t reserved;
} NovaWmDisplayGrant;

typedef struct NovaWmDisplayRequest {
    NovaWmRequest header;
    uint64_t generation;
    uint64_t grant;
    int32_t x, y;
    uint32_t width, height;
} NovaWmDisplayRequest;

#define NOVA_WM_SURFACE_LIMIT 64

/* LIST needs space for this entire structure. It returns the populated
 * prefix of header.size bytes, with surfaces ordered back to front. */
typedef struct NovaWmSurfaceList {
    NovaWmReply header;
    uint32_t count, reserved;
    NovaWmSurfaceDesc surfaces[NOVA_WM_SURFACE_LIMIT];
} NovaWmSurfaceList;

/* COPY returns the tightly packed bytes of the requested slice. */
typedef struct NovaWmCopySurfaceRequest {
    NovaWmRequest header;
    NovaWmSurfaceDesc expected;
    NovaWmSurfaceSlice slice;
} NovaWmCopySurfaceRequest;

_Static_assert(sizeof(NovaWmSurfaceList) == 3624, "WM surface list ABI");
_Static_assert(offsetof(NovaWmSurfaceList, surfaces) == 40, "WM surface list prefix ABI");
_Static_assert(sizeof(NovaWmCopySurfaceRequest) == 104, "WM surface copy request ABI");
_Static_assert(offsetof(NovaWmCopySurfaceRequest, slice) == 88, "WM surface copy slice ABI");
_Static_assert(sizeof(NovaWmDisplayGrant) == 88, "WM display grant ABI");
_Static_assert(sizeof(NovaWmDisplayRequest) == 64, "WM display request ABI");
_Static_assert(offsetof(NovaWmDisplayGrant, address) == 48, "WM display address ABI");
_Static_assert(sizeof(NovaWmRequest) == 32, "WM request ABI");
_Static_assert(sizeof(NovaWmReply) == 32, "WM reply ABI");
_Static_assert(offsetof(NovaWmRequest, sequence) == 16, "WM request sequence ABI");
_Static_assert(offsetof(NovaWmReply, session) == 24, "WM reply session ABI");
