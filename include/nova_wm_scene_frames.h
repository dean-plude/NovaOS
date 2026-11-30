/* Private frame metadata consumed by the Ring 3 compositor. */
#pragma once

#include "nova_wm_surface.h"
#include "nova_wm_calendar.h"

#define NOVA_WM_SCENE_TITLE_MAX 64
#define NOVA_WM_SCENE_ICON_SIDE 16
#define NOVA_WM_SCENE_ICON_SCALE_MAX 2

enum {
    NOVA_WM_SCENE_FRAME_ACTIVE     = 1u << 0,
    NOVA_WM_SCENE_FRAME_ACRYLIC    = 1u << 1,
    NOVA_WM_SCENE_FRAME_MAXIMIZED  = 1u << 2,
    NOVA_WM_SCENE_FRAME_FIXED_SIZE = 1u << 3,
    NOVA_WM_SCENE_FRAME_CALENDAR   = 1u << 4,
    NOVA_WM_SCENE_FRAME_NOTEPAD    = 1u << 5,
    NOVA_WM_SCENE_FRAME_TERMINAL   = 1u << 6,
    NOVA_WM_SCENE_FRAME_EXPLORER   = 1u << 7,
    NOVA_WM_SCENE_FRAME_SETTINGS   = 1u << 8,
    NOVA_WM_SCENE_FRAME_PHOTOS     = 1u << 9,
    NOVA_WM_SCENE_FRAME_WELCOME    = 1u << 10,
    NOVA_WM_SCENE_FRAME_STORE      = 1u << 11,
    NOVA_WM_SCENE_FRAME_POPUP      = 1u << 12,
    NOVA_WM_SCENE_FRAME_PLACEHOLDER = 1u << 13,
    NOVA_WM_SCENE_FRAME_NETWORK_PROMPT = 1u << 14,
};

#define NOVA_WM_SCENE_FRAME_NATIVE_MASK (NOVA_WM_SCENE_FRAME_CALENDAR | NOVA_WM_SCENE_FRAME_NOTEPAD | \
    NOVA_WM_SCENE_FRAME_TERMINAL | NOVA_WM_SCENE_FRAME_EXPLORER | NOVA_WM_SCENE_FRAME_SETTINGS | \
    NOVA_WM_SCENE_FRAME_PHOTOS | NOVA_WM_SCENE_FRAME_WELCOME | NOVA_WM_SCENE_FRAME_STORE | \
    NOVA_WM_SCENE_FRAME_PLACEHOLDER | NOVA_WM_SCENE_FRAME_NETWORK_PROMPT)

enum {
    NOVA_WM_SCENE_ICON_NONE,          /* frame's accent dot */
    NOVA_WM_SCENE_ICON_ARGB,          /* device-size straight-alpha 0xAARRGGBB */
    NOVA_WM_SCENE_ICON_TILE,          /* shared program glyph with icon_tint */
    NOVA_WM_SCENE_ICON_CALENDAR,      /* built-in Calendar glyph */
    NOVA_WM_SCENE_ICON_NOTEPAD,       /* built-in Notepad glyph */
    NOVA_WM_SCENE_ICON_TERMINAL,      /* built-in Terminal glyph */
    NOVA_WM_SCENE_ICON_EXPLORER,      /* built-in Explorer glyph */
    NOVA_WM_SCENE_ICON_SETTINGS,      /* built-in Settings glyph */
    NOVA_WM_SCENE_ICON_PHOTOS,        /* built-in Photos glyph */
    NOVA_WM_SCENE_ICON_WELCOME,       /* built-in Welcome glyph */
    NOVA_WM_SCENE_ICON_STORE,         /* built-in App Store glyph */
};

enum {
    NOVA_WM_SCENE_ICON_NATIVE_CALENDAR = 0x100, /* icon request: id is a kernel WND id */
    NOVA_WM_SCENE_ICON_NATIVE_NOTEPAD = 0x101,
    NOVA_WM_SCENE_ICON_NATIVE_TERMINAL = 0x102,
    NOVA_WM_SCENE_ICON_NATIVE_EXPLORER = 0x103,
    NOVA_WM_SCENE_ICON_NATIVE_SETTINGS = 0x104,
    NOVA_WM_SCENE_ICON_NATIVE_PHOTOS = 0x105,
    NOVA_WM_SCENE_ICON_NATIVE_WELCOME = 0x106,
    NOVA_WM_SCENE_ICON_NATIVE_STORE = 0x107,
    NOVA_WM_SCENE_ICON_NATIVE_PLACEHOLDER = 0x108,
};

typedef struct NovaWmSceneRect {
    int32_t x, y, w, h;
} NovaWmSceneRect;

typedef struct NovaWmSceneFrame {
    union {
        NovaWmSurfaceDesc surface;
        struct {
            NovaWmCalendarPaint paint;
            uint32_t window, reserved[3];
        } calendar;
        struct {
            uint32_t window, paint_operation, reserved[10];
        } native;                 /* native app with a separate snapshot */
    };
    NovaWmSceneRect frame, client;   /* desktop logical pixels */
    uint32_t style, accent, client_bg, flags, hover;
    uint32_t icon_scale, icon_kind, icon_tint;
    char title[NOVA_WM_SCENE_TITLE_MAX];
} NovaWmSceneFrame;

_Static_assert(sizeof(NovaWmSceneFrame) == 176, "WM scene frame ABI");
_Static_assert(offsetof(NovaWmSceneFrame, title) == 112, "WM scene frame title ABI");
