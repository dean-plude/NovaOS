/* Private ordinary window geometry transaction. */
#pragma once

#include "nova_wm.h"

enum { NOVA_WM_GEOMETRY_GET = 18, NOVA_WM_GEOMETRY_APPLY = 19 };
enum { NOVA_WM_EVENT_GEOMETRY_PENDING = 7, NOVA_WM_EVENT_GEOMETRY_INTENT = 8 };

enum {
    NOVA_WM_GEOMETRY_MAXIMIZED = 1u << 0,
    NOVA_WM_GEOMETRY_SNAPPED   = 1u << 1,
};

enum {
    NOVA_WM_GEOMETRY_CAPTION,
    NOVA_WM_GEOMETRY_DRAG_SAMPLE,
    NOVA_WM_GEOMETRY_RESIZE_SAMPLE,
    NOVA_WM_GEOMETRY_SNAP_LEFT,
    NOVA_WM_GEOMETRY_SNAP_RIGHT,
    NOVA_WM_GEOMETRY_SNAP_UP,
    NOVA_WM_GEOMETRY_SNAP_DOWN,
};

enum {
    NOVA_WM_GEOMETRY_MAXIMIZE = 1,
    NOVA_WM_GEOMETRY_RESTORE = 2,
    NOVA_WM_GEOMETRY_MOVE = 3,
    NOVA_WM_GEOMETRY_RESIZE = 4,
    NOVA_WM_GEOMETRY_TILE = 5,
};

typedef struct {
    int32_t x, y, w, h;
} NovaWmGeometryRect;

typedef struct {
    uint32_t window, flags;
    NovaWmGeometryRect frame, restore, work;
    uint32_t kind, edges;
    NovaWmGeometryRect start;          /* original resize frame or restored title's work area */
    int32_t x, y, anchor_x, anchor_y;   /* input coordinate and drag offset / resize origin */
} NovaWmGeometryState;

typedef struct {
    uint32_t window, action;
    NovaWmGeometryRect frame;
    uint32_t snap, reserved;           /* WM_SNAP_* preview for MOVE or destination for TILE */
} NovaWmGeometryDecision;

typedef struct {
    NovaWmReply header;
    NovaWmGeometryState state;
} NovaWmGeometryIntent;

typedef struct {
    NovaWmRequest header;
    NovaWmGeometryDecision decision;
} NovaWmGeometryApplyRequest;

_Static_assert(sizeof(NovaWmGeometryState) == 96, "WM geometry state ABI");
_Static_assert(sizeof(NovaWmGeometryIntent) == 128, "WM geometry intent ABI");
_Static_assert(sizeof(NovaWmGeometryApplyRequest) == 64, "WM geometry decision ABI");
