/* Private caption-button geometry transaction. */
#pragma once

#include "nova_wm.h"

enum { NOVA_WM_GEOMETRY_GET = 18, NOVA_WM_GEOMETRY_APPLY = 19 };
enum { NOVA_WM_EVENT_GEOMETRY_PENDING = 7, NOVA_WM_EVENT_GEOMETRY_INTENT = 8 };

enum {
    NOVA_WM_GEOMETRY_MAXIMIZED = 1u << 0,
    NOVA_WM_GEOMETRY_SNAPPED   = 1u << 1,
};

enum {
    NOVA_WM_GEOMETRY_MAXIMIZE = 1,
    NOVA_WM_GEOMETRY_RESTORE = 2,
};

typedef struct {
    int32_t x, y, w, h;
} NovaWmGeometryRect;

typedef struct {
    uint32_t window, flags;
    NovaWmGeometryRect frame, restore, work;
} NovaWmGeometryState;

typedef struct {
    uint32_t window, action;
    NovaWmGeometryRect frame;
} NovaWmGeometryDecision;

typedef struct {
    NovaWmReply header;
    NovaWmGeometryState state;
} NovaWmGeometryIntent;

typedef struct {
    NovaWmRequest header;
    NovaWmGeometryDecision decision;
} NovaWmGeometryApplyRequest;

_Static_assert(sizeof(NovaWmGeometryState) == 56, "WM geometry state ABI");
_Static_assert(sizeof(NovaWmGeometryIntent) == 88, "WM geometry intent ABI");
_Static_assert(sizeof(NovaWmGeometryApplyRequest) == 56, "WM geometry decision ABI");
